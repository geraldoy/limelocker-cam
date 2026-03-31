#include "sd_writer.h"
#include "../config.h"
#include <driver/gpio.h>
#include <FS.h>
#include <time.h>

// Board-specific SD includes
#if HAS_SD_MMC
  #include <SD_MMC.h>
  #define SD_FS SD_MMC
#elif HAS_SD_SPI
  #include <SD.h>
  #include <SPI.h>
  static SPIClass s_sd_spi(HSPI);
  #define SD_FS SD
#endif

static bool s_initialized = false;
static bool s_sd_ok = false;
static bool s_new_sd_alert = false;
static uint64_t s_total_bytes = 0;
static uint64_t s_used_bytes = 0;

// NO_SD fallback: PSRAM ring buffer (FR29)
#define PSRAM_RING_SLOTS    10
#define PSRAM_SLOT_SIZE     (120 * 1024)  // 120KB max per UXGA JPEG

typedef struct {
    uint8_t* data;
    size_t   len;
    bool     occupied;
} psram_slot_t;

static psram_slot_t s_ring[PSRAM_RING_SLOTS];
static int s_ring_head = 0;          // Next slot to write
static bool s_ring_initialized = false;
static unsigned long s_last_remount_attempt = 0;
static const unsigned long REMOUNT_INTERVAL_MS = 30000;  // 30s
static const char* s_camera_id_cache = NULL;  // Cached for re-mount

// ============================================================
// Board-specific SD mount
// ============================================================

static bool sd_mount() {
#if HAS_SD_MMC
    // E2 — SPI bus reset: mandatory on every boot to recover from hot-swap/brownout lockup
    log_i("SD_MMC: SPI bus reset (gpio_reset_pin on GPIO %d, %d, %d)",
          PIN_SD_DATA, PIN_SD_CLK, PIN_SD_CMD);
    gpio_reset_pin((gpio_num_t)PIN_SD_DATA);  // GPIO 2
    gpio_reset_pin((gpio_num_t)PIN_SD_CLK);   // GPIO 14
    gpio_reset_pin((gpio_num_t)PIN_SD_CMD);   // GPIO 15
    delay(100);  // E2: 100ms settle after reset

    log_i("SD_MMC: CLK=%d, CMD=%d, D0=%d (1-bit mode)",
          PIN_SD_CLK, PIN_SD_CMD, PIN_SD_DATA);

    if (!SD_MMC.begin("/sdcard", true)) {
        log_e("SD_MMC.begin() failed even with pull-ups (error 0x107)");
        log_e("Possible hardware issue: SD card slot or module defective");
        return false;
    }
    s_total_bytes = SD_MMC.totalBytes();
    s_used_bytes = SD_MMC.usedBytes();
    log_i("SD_MMC mounted: %lluMB total, %lluMB used",
          s_total_bytes / (1024 * 1024), s_used_bytes / (1024 * 1024));
    return true;

#elif HAS_SD_SPI
    // T-Camera Plus: SPI SD on shared bus with TFT
    s_sd_spi.begin(SPI_SCLK, SPI_MISO, SPI_MOSI, PIN_SD_CS);

    if (!SD.begin(PIN_SD_CS, s_sd_spi)) {
        log_e("SD SPI mount failed (CS=%d)", PIN_SD_CS);
        return false;
    }
    s_total_bytes = SD.totalBytes();
    s_used_bytes = SD.usedBytes();
    log_i("SD SPI mounted: %lluMB total, %lluMB used",
          s_total_bytes / (1024 * 1024), s_used_bytes / (1024 * 1024));
    return true;

#else
    log_e("No SD card support on this board");
    return false;
#endif
}

// ============================================================
// Health check: write → read → verify → delete
// ============================================================

static bool sd_health_check() {
    const char* test_path = "/sdcard/.health_test";
#if HAS_SD_SPI
    test_path = "/.health_test";
#endif

    const char* test_data = "LimeLocker-Cam health check 1234567890";
    size_t test_len = strlen(test_data);

    // Write test file
    File f = SD_FS.open(test_path, FILE_WRITE);
    if (!f) {
        log_e("Health check: cannot create test file");
        return false;
    }
    size_t written = f.write((const uint8_t*)test_data, test_len);
    f.close();

    if (written != test_len) {
        log_e("Health check: write size mismatch (%u vs %u)", written, test_len);
        SD_FS.remove(test_path);
        return false;
    }

    // Read back and verify
    f = SD_FS.open(test_path, FILE_READ);
    if (!f) {
        log_e("Health check: cannot read test file");
        return false;
    }
    char read_buf[64] = {0};
    size_t read_len = f.read((uint8_t*)read_buf, sizeof(read_buf) - 1);
    f.close();

    SD_FS.remove(test_path);

    if (read_len != test_len || memcmp(read_buf, test_data, test_len) != 0) {
        log_e("Health check: data verification failed");
        return false;
    }

    log_i("SD health check passed");
    return true;
}

// ============================================================
// Marker file: .limecam_id
// ============================================================

static void sd_check_marker(const char* camera_id) {
    const char* marker_path = "/sdcard/.limecam_id";
#if HAS_SD_SPI
    marker_path = "/.limecam_id";
#endif

    if (SD_FS.exists(marker_path)) {
        File f = SD_FS.open(marker_path, FILE_READ);
        if (f) {
            char buf[64] = {0};
            f.read((uint8_t*)buf, sizeof(buf) - 1);
            f.close();
            log_i("SD marker: %s", buf);
        }
        s_new_sd_alert = false;
    } else {
        // New or formatted SD card
        File f = SD_FS.open(marker_path, FILE_WRITE);
        if (f) {
            f.printf("%s\n", camera_id);
            f.close();
            log_w("New SD card detected — marker created for %s", camera_id);
        }
        s_new_sd_alert = true;
    }
}

// ============================================================
// NO_SD fallback: PSRAM ring buffer (FR29)
// ============================================================

static void ring_init() {
    if (s_ring_initialized) return;

    for (int i = 0; i < PSRAM_RING_SLOTS; i++) {
        s_ring[i].data = (uint8_t*)ps_malloc(PSRAM_SLOT_SIZE);
        s_ring[i].len = 0;
        s_ring[i].occupied = false;
        if (!s_ring[i].data) {
            log_e("PSRAM ring: failed to allocate slot %d (%d bytes)", i, PSRAM_SLOT_SIZE);
            // Partial allocation is OK — use whatever slots we got
            break;
        }
    }
    s_ring_initialized = true;
    log_i("PSRAM ring buffer: %d slots x %dKB", PSRAM_RING_SLOTS, PSRAM_SLOT_SIZE / 1024);
}

static bool ring_save(const uint8_t* buf, size_t len) {
    if (!s_ring_initialized) ring_init();

    if (len > PSRAM_SLOT_SIZE) {
        log_w("PSRAM ring: frame too large (%u > %d), skipping", len, PSRAM_SLOT_SIZE);
        return false;
    }

    // Find next slot (circular — overwrite oldest if full)
    psram_slot_t* slot = &s_ring[s_ring_head];
    if (!slot->data) {
        log_e("PSRAM ring: slot %d not allocated", s_ring_head);
        return false;
    }

    if (slot->occupied) {
        log_d("PSRAM ring: overwriting slot %d (oldest)", s_ring_head);
    }

    memcpy(slot->data, buf, len);
    slot->len = len;
    slot->occupied = true;

    s_ring_head = (s_ring_head + 1) % PSRAM_RING_SLOTS;
    log_d("PSRAM ring: saved %u bytes to slot %d", len, (s_ring_head - 1 + PSRAM_RING_SLOTS) % PSRAM_RING_SLOTS);
    return true;
}

// Attempt SD re-mount (called periodically when in NO_SD mode)
static bool sd_try_remount() {
    unsigned long now = millis();
    if (now - s_last_remount_attempt < REMOUNT_INTERVAL_MS) return false;
    s_last_remount_attempt = now;

    log_i("Attempting SD re-mount...");
    if (sd_mount()) {
        if (sd_health_check()) {
            sd_check_marker(s_camera_id_cache ? s_camera_id_cache : "unknown");
            // Create base directories
            const char* capture_base = "/sdcard/capture";
            const char* uploaded_base = "/sdcard/uploaded";
#if HAS_SD_SPI
            capture_base = "/capture";
            uploaded_base = "/uploaded";
#endif
            SD_FS.mkdir(capture_base);
            SD_FS.mkdir(uploaded_base);

            s_sd_ok = true;
            log_i("SD re-mount successful! Exiting NO_SD mode.");
            return true;
        }
    }
    log_w("SD re-mount failed — will retry in %lus", REMOUNT_INTERVAL_MS / 1000);
    return false;
}

// ============================================================
// Public API
// ============================================================

bool sd_writer_init(const char* camera_id) {
    if (s_initialized) return s_sd_ok;

    s_initialized = true;
    s_camera_id_cache = camera_id;  // Cache for re-mount attempts

    if (!sd_mount()) {
        s_sd_ok = false;
        log_w("SD init failed — entering NO_SD mode (PSRAM ring buffer active)");
        ring_init();
        return false;
    }

    if (!sd_health_check()) {
        s_sd_ok = false;
        log_w("SD health check failed — entering NO_SD mode (PSRAM ring buffer active)");
        ring_init();
        // Unmount to prevent repeated error spam
#if HAS_SD_MMC
        SD_MMC.end();
#elif HAS_SD_SPI
        SD.end();
#endif
        return false;
    }

    sd_check_marker(camera_id);

    // Create base directories
    const char* capture_base = "/sdcard/capture";
    const char* uploaded_base = "/sdcard/uploaded";
#if HAS_SD_SPI
    capture_base = "/capture";
    uploaded_base = "/uploaded";
#endif
    SD_FS.mkdir(capture_base);
    SD_FS.mkdir(uploaded_base);

    s_sd_ok = true;
    log_i("SD writer initialized — %s", BOARD_NAME);
    return true;
}

bool sd_writer_save(const uint8_t* buf, size_t len, const char* camera_id,
                    const char* booking_id, capture_result_t* result) {
    if (!s_sd_ok) {
        // NO_SD mode: try re-mount, fallback to PSRAM ring buffer
        if (!sd_try_remount()) {
            log_d("NO_SD mode: saving to PSRAM ring buffer");
            return ring_save(buf, len);
        }
        // Re-mount succeeded — fall through to normal SD save
    }

    // Get current time for directory and filename
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo, 100)) {
        log_w("Time not available — using millis fallback");
        // Fallback: use millis-based pseudo path
        timeinfo.tm_year = 2026 - 1900;
        timeinfo.tm_mon = 0;
        timeinfo.tm_mday = 1;
        timeinfo.tm_hour = (millis() / 3600000) % 24;
        timeinfo.tm_min = (millis() / 60000) % 60;
        timeinfo.tm_sec = (millis() / 1000) % 60;
    }

    // Build directory path: /capture/YYYY/MM/DD/
    char dir_path[48];
    const char* prefix = "/sdcard";
#if HAS_SD_SPI
    prefix = "";
#endif
    snprintf(dir_path, sizeof(dir_path), "%s/capture/%04d/%02d/%02d",
             prefix,
             timeinfo.tm_year + 1900,
             timeinfo.tm_mon + 1,
             timeinfo.tm_mday);

    // Create directories as needed
    char mkdir_buf[48];
    snprintf(mkdir_buf, sizeof(mkdir_buf), "%s/capture/%04d",
             prefix, timeinfo.tm_year + 1900);
    SD_FS.mkdir(mkdir_buf);
    snprintf(mkdir_buf, sizeof(mkdir_buf), "%s/capture/%04d/%02d",
             prefix, timeinfo.tm_year + 1900, timeinfo.tm_mon + 1);
    SD_FS.mkdir(mkdir_buf);
    SD_FS.mkdir(dir_path);

    // Build filename: HH-MM-SS_{camera_id}[_{booking_id}].jpg
    char filename[96];
    if (booking_id && booking_id[0] != '\0') {
        snprintf(filename, sizeof(filename), "%s/%02d-%02d-%02d_%s_%s.jpg",
                 dir_path,
                 timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec,
                 camera_id, booking_id);
    } else {
        snprintf(filename, sizeof(filename), "%s/%02d-%02d-%02d_%s.jpg",
                 dir_path,
                 timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec,
                 camera_id);
    }

    // Open → write → close (E2: never keep handles open)
    File f = SD_FS.open(filename, FILE_WRITE);
    if (!f) {
        log_e("Cannot create file: %s", filename);
        return false;
    }

    size_t written = f.write(buf, len);
    f.close();

    if (written != len) {
        log_e("Write size mismatch: %u vs %u for %s", written, len, filename);
        return false;
    }

    // Populate result
    if (result) {
        strncpy(result->filename, filename, sizeof(result->filename) - 1);
        result->file_size = len;
    }

    log_i("Saved: %s (%u bytes)", filename, len);
    return true;
}

// Helper: delete oldest .jpg files in a directory tree, return count deleted
static int sd_delete_oldest_in(const char* base_path, bool only_untagged, int max_delete) {
    int deleted = 0;

    File root = SD_FS.open(base_path);
    if (!root || !root.isDirectory()) return 0;

    // Scan year directories (YYYY) — sorted ascending = oldest first
    File year_dir = root.openNextFile();
    while (year_dir && deleted < max_delete) {
        if (!year_dir.isDirectory()) { year_dir = root.openNextFile(); continue; }

        File month_dir_parent = SD_FS.open(year_dir.path());
        File month_dir = month_dir_parent.openNextFile();
        while (month_dir && deleted < max_delete) {
            if (!month_dir.isDirectory()) { month_dir = month_dir_parent.openNextFile(); continue; }

            File day_dir_parent = SD_FS.open(month_dir.path());
            File day_dir = day_dir_parent.openNextFile();
            while (day_dir && deleted < max_delete) {
                if (!day_dir.isDirectory()) { day_dir = day_dir_parent.openNextFile(); continue; }

                // Scan .jpg files in this day directory
                File jpg_dir = SD_FS.open(day_dir.path());
                File jpg_file = jpg_dir.openNextFile();
                while (jpg_file && deleted < max_delete) {
                    if (!jpg_file.isDirectory()) {
                        String name = jpg_file.name();
                        if (name.endsWith(".jpg")) {
                            // If only_untagged, skip files with booking_id (3+ underscores)
                            if (only_untagged) {
                                int underscores = 0;
                                for (unsigned int i = 0; i < name.length(); i++) {
                                    if (name[i] == '_') underscores++;
                                }
                                // HH-MM-SS_camera_id.jpg = 1 underscore (untagged)
                                // HH-MM-SS_camera_id_booking.jpg = 2+ underscores (tagged)
                                if (underscores >= 2) {
                                    jpg_file = jpg_dir.openNextFile();
                                    continue;
                                }
                            }
                            String path = jpg_file.path();
                            jpg_file.close();
                            if (SD_FS.remove(path.c_str())) {
                                log_w("Cleanup: deleted %s", path.c_str());
                                deleted++;
                            }
                            jpg_file = jpg_dir.openNextFile();
                            continue;
                        }
                    }
                    jpg_file = jpg_dir.openNextFile();
                }
                jpg_dir.close();

                day_dir = day_dir_parent.openNextFile();
            }
            day_dir_parent.close();

            month_dir = month_dir_parent.openNextFile();
        }
        month_dir_parent.close();

        year_dir = root.openNextFile();
    }
    root.close();

    return deleted;
}

static void sd_refresh_usage() {
#if HAS_SD_MMC
    s_total_bytes = SD_MMC.totalBytes();
    s_used_bytes = SD_MMC.usedBytes();
#elif HAS_SD_SPI
    s_total_bytes = SD.totalBytes();
    s_used_bytes = SD.usedBytes();
#endif
}

void sd_writer_check_capacity() {
    if (!s_sd_ok) return;

    sd_refresh_usage();
    uint32_t used_pct = (s_total_bytes > 0) ? (s_used_bytes * 100 / s_total_bytes) : 0;

    if (used_pct < SD_CLEANUP_THRESHOLD_PCT) return;

    log_w("SD at %u%% capacity — starting cleanup (threshold: %d%%)",
          used_pct, SD_CLEANUP_THRESHOLD_PCT);

    // Phase 1: Delete oldest files in /uploaded/ first (already confirmed uploaded)
    const char* uploaded_path = "/sdcard/uploaded";
    const char* capture_path = "/sdcard/capture";
#if HAS_SD_SPI
    uploaded_path = "/uploaded";
    capture_path = "/capture";
#endif

    int phase1_deleted = sd_delete_oldest_in(uploaded_path, false, 50);
    log_i("Cleanup phase 1: deleted %d files from /uploaded/", phase1_deleted);

    // Re-check capacity
    sd_refresh_usage();
    used_pct = (s_total_bytes > 0) ? (s_used_bytes * 100 / s_total_bytes) : 0;

    if (used_pct < SD_CLEANUP_THRESHOLD_PCT) {
        log_i("Cleanup complete — now at %u%%", used_pct);
        return;
    }

    // Phase 2: Delete oldest UNTAGGED files in /capture/ (no booking_id = less valuable)
    int phase2_deleted = sd_delete_oldest_in(capture_path, true, 50);
    log_i("Cleanup phase 2: deleted %d untagged files from /capture/", phase2_deleted);

    sd_refresh_usage();
    used_pct = (s_total_bytes > 0) ? (s_used_bytes * 100 / s_total_bytes) : 0;
    log_i("Cleanup done — now at %u%% (%d + %d files deleted)",
          used_pct, phase1_deleted, phase2_deleted);
}

bool sd_writer_is_ok() {
    return s_sd_ok;
}

bool sd_writer_is_new_sd() {
    return s_new_sd_alert;
}

uint32_t sd_writer_free_pct() {
    if (s_total_bytes == 0) return 0;
    return 100 - (uint32_t)(s_used_bytes * 100 / s_total_bytes);
}

// ============================================================
// SD Format (recovery function)
// ============================================================

bool sd_writer_format(bool confirm) {
    if (!confirm) {
        log_w("SD format requires explicit confirmation (or NVS flag)");
        return false;
    }

    log_w("==============================================");
    log_w("WARNING: Formatting SD card to FAT32!");
    log_w("All data on SD card will be PERMANENTLY deleted!");
    log_w("==============================================");

#if HAS_SD_MMC
    // Unmount first
    SD_MMC.end();
    delay(500);

    // Try to mount with format flag
    // Note: SD_MMC.begin() format parameter is not well documented
    // We'll create a fresh filesystem by mounting and erasing all
    if (!SD_MMC.begin("/sdcard", true, false)) {
        log_e("SD_MMC begin failed after format attempt");
        return false;
    }

    // Erase all files by deleting everything at root
    // This is not a true low-level format but clears the filesystem
    log_i("Erasing all files from SD card...");
    File root = SD_MMC.open("/");
    if (root) {
        File file = root.openNextFile();
        while (file) {
            String filepath = file.name();
            if (!filepath.startsWith("/SYS")) {
                SD_MMC.remove(filepath);
                log_d("Deleted: %s", filepath.c_str());
            }
            file.close();
            file = root.openNextFile();
        }
        root.close();
    }

    // Create base directories
    SD_MMC.mkdir("/capture");
    SD_MMC.mkdir("/uploaded");

    log_i("SD card filesystem reset complete!");

#elif HAS_SD_SPI
    SD.end();
    delay(500);

    // Similar approach for SPI SD
    if (!SD.begin(PIN_SD_CS, s_sd_spi)) {
        log_e("SD SPI begin failed after format attempt");
        return false;
    }

    // Erase all files
    File root = SD.open("/");
    if (root) {
        File file = root.openNextFile();
        while (file) {
            String filepath = file.name();
            if (!filepath.startsWith("/SYS")) {
                SD.remove(filepath);
            }
            file.close();
            file = root.openNextFile();
        }
        root.close();
    }

    SD.mkdir("/capture");
    SD.mkdir("/uploaded");

    log_i("SD card filesystem reset complete!");

#else
    log_e("No SD card support on this board");
    return false;
#endif

    // Reset state
    s_sd_ok = true;
    s_new_sd_alert = true;

    log_i("SD card ready for use!");
    return true;
}
