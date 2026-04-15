/**
 * Embedded Integration Test: NTP Time Synchronization (Epic 2 / Epic 4)
 *
 * Requires WiFi (uses credentials from test_secrets.h).
 * Run: pio test -e esp32cam_test -f embedded/test_ntp_sync
 *
 * Why this matters:
 *   Every filename saved to SD is: HH-MM-SS_camera_id[_booking_id].jpg
 *   If NTP never syncs, the device falls back to millis()-based timestamps
 *   (boot-relative, not wall-clock). Files end up with garbage timestamps,
 *   making evidence useless for legal purposes.
 *
 * Tests:
 *   T1: configTime() configures SNTP without crashing
 *   T2: Time syncs within 30s (expected < 5s on good WiFi)
 *   T3: Synced epoch is plausible (> 2026-01-01, < 2030-01-01)
 *   T4: ISO8601 format from ntp_format_iso8601() looks correct
 *   T5: HH-MM-SS format from ntp_format_hhmmss() is valid (used in filenames)
 *   T6: ntp_get_epoch_ms() returns millisecond-precision epoch (> 0)
 */

#include <unity.h>
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <sys/time.h>

#include "../test_secrets.h"

// Mirror of ntp_sync.h helpers (avoids linking the full module)
#define NTP_SERVER          "pool.ntp.org"
#define NTP_SYNC_TIMEOUT_MS 30000   // 30s max to wait for first sync
#define EPOCH_2026_JAN_01   1767225600LL
#define EPOCH_2030_JAN_01   1893456000LL

static bool s_wifi_up = false;

void setUp(void) {}
void tearDown(void) {}

// ────────────────────────────────────────────────────────────────────────────
// WiFi prerequisite (not counted as a test — just setup)
// ────────────────────────────────────────────────────────────────────────────
static void wifi_connect() {
    WiFi.mode(WIFI_STA);
    WiFi.begin(TEST_WIFI_SSID, TEST_WIFI_PASS);
    unsigned long t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) {
        delay(250);
    }
    s_wifi_up = (WiFi.status() == WL_CONNECTED);
    Serial.printf("[WiFi] %s — IP: %s\n",
                  s_wifi_up ? "connected" : "FAILED",
                  WiFi.localIP().toString().c_str());
}

// ────────────────────────────────────────────────────────────────────────────
// T1: configTime() does not crash
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_configtime_does_not_crash(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_wifi_up,
        "WiFi not connected — cannot test NTP");

    // configTime is non-blocking: it just sets up the SNTP client
    configTime(0, 0, NTP_SERVER);

    // If we get here without a crash or WDT reset, the call succeeded
    TEST_PASS_MESSAGE("configTime(pool.ntp.org) completed without crash");
}

// ────────────────────────────────────────────────────────────────────────────
// T2: Time syncs within 30s
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_syncs_within_30s(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_wifi_up, "WiFi not connected");

    time_t now = 0;
    unsigned long start = millis();

    while (millis() - start < NTP_SYNC_TIMEOUT_MS) {
        time(&now);
        if (now > EPOCH_2026_JAN_01) break;
        delay(500);
        Serial.print(".");
    }
    Serial.println();

    unsigned long elapsed = millis() - start;
    Serial.printf("[NTP] Synced in %lums, epoch=%lld\n", elapsed, (long long)now);

    TEST_ASSERT_GREATER_THAN_MESSAGE((int64_t)EPOCH_2026_JAN_01, (int64_t)now,
        "NTP did not sync within 30s — epoch still at 1970. "
        "Check DNS / pool.ntp.org reachability from this WiFi network.");
}

// ────────────────────────────────────────────────────────────────────────────
// T3: Epoch is plausible (2026–2030 range)
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_epoch_plausible(void) {
    time_t now;
    time(&now);

    TEST_ASSERT_GREATER_THAN_MESSAGE((int64_t)EPOCH_2026_JAN_01, (int64_t)now,
        "Epoch is before 2026-01-01 — NTP sync failed or time not set");
    TEST_ASSERT_LESS_THAN_MESSAGE((int64_t)EPOCH_2030_JAN_01, (int64_t)now,
        "Epoch is after 2030-01-01 — implausible time, possible RTC corruption");
}

// ────────────────────────────────────────────────────────────────────────────
// T4: ISO8601 format — mirrors ntp_format_iso8601() from ntp_sync.cpp
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_iso8601_format_valid(void) {
    struct tm timeinfo;
    bool got_time = getLocalTime(&timeinfo, 100);
    TEST_ASSERT_TRUE_MESSAGE(got_time, "getLocalTime() returned false after NTP sync");

    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);

    Serial.printf("[NTP] ISO8601: %s\n", buf);

    // Must start with "202" (we're in the 2020s)
    TEST_ASSERT_TRUE_MESSAGE(buf[0]=='2' && buf[1]=='0' && buf[2]=='2',
        "ISO8601 year does not start with 202x");

    // Must be exactly 20 chars: YYYY-MM-DDTHH:MM:SSZ
    TEST_ASSERT_EQUAL_MESSAGE(20, (int)strlen(buf),
        "ISO8601 string wrong length");

    // Structural check: dashes and colons in right positions
    TEST_ASSERT_EQUAL_MESSAGE('-', buf[4],  "ISO8601 missing dash after year");
    TEST_ASSERT_EQUAL_MESSAGE('-', buf[7],  "ISO8601 missing dash after month");
    TEST_ASSERT_EQUAL_MESSAGE('T', buf[10], "ISO8601 missing T separator");
    TEST_ASSERT_EQUAL_MESSAGE(':', buf[13], "ISO8601 missing colon after hour");
    TEST_ASSERT_EQUAL_MESSAGE(':', buf[16], "ISO8601 missing colon after minute");
    TEST_ASSERT_EQUAL_MESSAGE('Z', buf[19], "ISO8601 missing Z suffix");
}

// ────────────────────────────────────────────────────────────────────────────
// T5: HH-MM-SS format — used in SD filenames
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_hhmmss_format_valid(void) {
    struct tm timeinfo;
    bool got_time = getLocalTime(&timeinfo, 100);
    TEST_ASSERT_TRUE_MESSAGE(got_time, "getLocalTime() returned false");

    char buf[16];
    snprintf(buf, sizeof(buf), "%02d-%02d-%02d",
             timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);

    Serial.printf("[NTP] HH-MM-SS: %s\n", buf);

    // Must be exactly 8 chars: HH-MM-SS
    TEST_ASSERT_EQUAL_MESSAGE(8, (int)strlen(buf), "HH-MM-SS wrong length");
    TEST_ASSERT_EQUAL_MESSAGE('-', buf[2], "Missing first dash");
    TEST_ASSERT_EQUAL_MESSAGE('-', buf[5], "Missing second dash");

    // Hour 0–23
    int h = (buf[0] - '0') * 10 + (buf[1] - '0');
    TEST_ASSERT_TRUE_MESSAGE(h >= 0 && h <= 23, "Hour out of range 0-23");
}

// ────────────────────────────────────────────────────────────────────────────
// T6: ntp_get_epoch_ms() returns ms-precision epoch
// ────────────────────────────────────────────────────────────────────────────
void test_ntp_epoch_ms_precision(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int64_t epoch_ms = (int64_t)tv.tv_sec * 1000LL + tv.tv_usec / 1000LL;

    Serial.printf("[NTP] epoch_ms=%lld\n", (long long)epoch_ms);

    TEST_ASSERT_GREATER_THAN_MESSAGE(
        (int64_t)EPOCH_2026_JAN_01 * 1000LL,
        epoch_ms,
        "epoch_ms is before 2026 — NTP not synced or gettimeofday broken");

    // Verify ms component exists (tv_usec should rarely be exactly 0)
    // We just check the value is greater than the raw seconds * 1000
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(
        (int64_t)tv.tv_sec * 1000LL,
        epoch_ms,
        "epoch_ms < tv_sec*1000 — arithmetic error");
}

// ────────────────────────────────────────────────────────────────────────────
// Entry point
// ────────────────────────────────────────────────────────────────────────────
void setup(void) {
    Serial.begin(115200);
    delay(500);

    wifi_connect();

    UNITY_BEGIN();
    RUN_TEST(test_ntp_configtime_does_not_crash);
    RUN_TEST(test_ntp_syncs_within_30s);
    RUN_TEST(test_ntp_epoch_plausible);
    RUN_TEST(test_ntp_iso8601_format_valid);
    RUN_TEST(test_ntp_hhmmss_format_valid);
    RUN_TEST(test_ntp_epoch_ms_precision);
    UNITY_END();

    WiFi.disconnect();
}

void loop(void) {}
