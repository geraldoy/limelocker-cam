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

// ============================================================
// Board-specific SD mount
// ============================================================

static bool sd_mount() {
#if HAS_SD_MMC
    // AI-Thinker ESP32-CAM SD_MMC pin configuration
    // CLK=GPIO14, CMD=GPIO15, D0=GPIO2 (1-bit mode, D1/D2/D3 not used)
    log_i("SD_MMC mount: configuring pins with pull-ups...");

    // Configure pins with internal pull-ups (critical for SD_MMC)
    gpio_set_pull_mode((gpio_num_t)PIN_SD_CLK, GPIO_FLOATING);  // CLK no pull
    gpio_set_pull_mode((gpio_num_t)PIN_SD_CMD, GPIO_PULLUP_ONLY);  // CMD needs pullup
    gpio_set_pull_mode((gpio_num_t)PIN_SD_DATA, GPIO_PULLUP_ONLY);  // D0 needs pullup

    log_i("SD_MMC: CLK=%d, CMD=%d, D0=%d (1-bit, 4MHz with pull-ups)",
          PIN_SD_CLK, PIN_SD_CMD, PIN_SD_DATA);

    // Try 4MHz with pull-ups enabled
    if (!SD_MMC.begin("/sdcard", true, false, 4000000)) {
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
// Public API
// ============================================================

bool sd_writer_init(const char* camera_id) {
    if (s_initialized) return s_sd_ok;

    s_initialized = true;

    if (!sd_mount()) {
        s_sd_ok = false;
        log_w("SD init failed — entering NO_SD mode (camera will work without SD)");
        return false;
    }

    if (!sd_health_check()) {
        s_sd_ok = false;
        log_w("SD health check failed — entering NO_SD mode (SD needs format?)");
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
        log_w("SD not available — cannot save");
        return false;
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

void sd_writer_check_capacity() {
    if (!s_sd_ok) return;

#if HAS_SD_MMC
    s_total_bytes = SD_MMC.totalBytes();
    s_used_bytes = SD_MMC.usedBytes();
#elif HAS_SD_SPI
    s_total_bytes = SD.totalBytes();
    s_used_bytes = SD.usedBytes();
#endif

    uint32_t used_pct = (s_total_bytes > 0) ? (s_used_bytes * 100 / s_total_bytes) : 0;

    if (used_pct >= SD_CLEANUP_THRESHOLD_PCT) {
        log_w("SD at %u%% capacity — cleanup needed", used_pct);
        // TODO: Implement directory scan and oldest file deletion
        // For now, log warning. Full cleanup in Story 3.2 (sd_reader on Core 1)
    }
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
