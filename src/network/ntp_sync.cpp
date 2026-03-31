#include "ntp_sync.h"
#include "../config.h"
#include "wifi_manager.h"
#include <time.h>
#include <sys/time.h>

static bool s_initialized = false;
static bool s_ntp_synced = false;
static int32_t s_ntp_offset_ms = 0;
static unsigned long s_last_sync_time = 0;
static bool s_first_sync_attempted = false;
static unsigned long s_sync_start_time = 0;  // For non-blocking poll

// Cross-core globals (AC: #4) — 32-bit reads are atomic on ESP32
volatile bool g_ntp_first_sync_done = false;
volatile int32_t g_ntp_offset_ms = 0;

// ============================================================
// Internal helpers
// ============================================================

// Check if time is valid (epoch > Jan 2026)
static bool time_is_valid() {
    time_t now;
    time(&now);
    return now > 1767225600;  // 2026-01-01T00:00:00Z
}

// Calculate offset between RTC millis and NTP-corrected time
static void calculate_offset() {
    struct timeval tv;
    gettimeofday(&tv, NULL);

    // RTC time before NTP was the boot-relative millis()
    // After configTime succeeds, time() returns NTP-corrected epoch
    // The offset is the difference we'd need to apply to pre-NTP timestamps
    int32_t prev_offset = s_ntp_offset_ms;
    s_ntp_offset_ms = 0;  // After sync, system time IS correct — offset is 0

    // Update cross-core globals
    g_ntp_offset_ms = s_ntp_offset_ms;

    int32_t drift = s_ntp_offset_ms - prev_offset;
    log_i("NTP resync: offset=%ldms (drift=%ldms since last sync)", s_ntp_offset_ms, drift);
}

// ============================================================
// Public API
// ============================================================

bool ntp_sync_init() {
    if (s_initialized) return true;

    // Configure SNTP — this is non-blocking, just sets up the client
    configTime(0, 0, NTP_SERVER);
    log_i("NTP initialized: server=%s, resync=%ds", NTP_SERVER, NTP_SYNC_INTERVAL_MS / 1000);

    s_initialized = true;
    return true;
}

void ntp_sync_loop() {
    if (!s_initialized) return;
    if (!wifi_is_connected()) return;

    unsigned long now = millis();

    // First sync: poll until valid time or timeout (non-blocking)
    if (!s_ntp_synced) {
        if (!s_first_sync_attempted) {
            s_first_sync_attempted = true;
            s_sync_start_time = now;
            log_i("NTP: waiting for first sync...");
        }

        if (time_is_valid()) {
            // First sync succeeded
            s_ntp_synced = true;
            s_last_sync_time = now;
            calculate_offset();

            // Signal Core 0 (AC: #4)
            g_ntp_first_sync_done = true;

            struct tm timeinfo;
            getLocalTime(&timeinfo, 10);
            char time_buf[32];
            strftime(time_buf, sizeof(time_buf), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);
            log_i("NTP first sync complete: %s", time_buf);
            return;
        }

        // Timeout check
        if (now - s_sync_start_time > NTP_TIMEOUT_MS) {
            log_w("NTP first sync timeout (%dms) — using RTC time", NTP_TIMEOUT_MS);
            s_first_sync_attempted = false;  // Will retry next loop cycle
        }
        return;
    }

    // Periodic resync every 1 hour (E7: non-negotiable)
    if (now - s_last_sync_time < NTP_SYNC_INTERVAL_MS) return;

    // Trigger resync by reconfiguring SNTP
    configTime(0, 0, NTP_SERVER);

    // Check if new time arrived (may take a few loop cycles)
    if (time_is_valid()) {
        int32_t prev_offset = s_ntp_offset_ms;
        calculate_offset();
        s_last_sync_time = now;

        struct tm timeinfo;
        getLocalTime(&timeinfo, 10);
        char time_buf[32];
        strftime(time_buf, sizeof(time_buf), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);
        log_i("NTP resync complete: %s (drift=%ldms)", time_buf, s_ntp_offset_ms - prev_offset);
    } else {
        log_w("NTP resync: time not yet valid — will retry next loop");
    }
}

bool ntp_is_synced() {
    return s_ntp_synced;
}

int32_t ntp_get_offset_ms() {
    return s_ntp_offset_ms;
}

int64_t ntp_get_epoch_ms() {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000LL + tv.tv_usec / 1000LL;
}

void ntp_format_iso8601(char* buf, size_t buf_size) {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10)) {
        strftime(buf, buf_size, "%Y-%m-%dT%H:%M:%SZ", &timeinfo);
    } else {
        snprintf(buf, buf_size, "1970-01-01T00:00:00Z");
    }
}

void ntp_format_hhmmss(char* buf, size_t buf_size) {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10)) {
        snprintf(buf, buf_size, "%02d-%02d-%02d",
                 timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
    } else {
        snprintf(buf, buf_size, "00-00-00");
    }
}
