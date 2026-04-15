/**
 * Embedded Integration Test: SD Card Write / Read / Verify (Epic 2)
 *
 * Requires physical ESP32-CAM with a formatted SD card inserted.
 * Run: pio test -e esp32cam_test -f embedded/test_sd_write
 *
 * Test sequence (intentional order — each test depends on the previous):
 *   1. Mount the SD card via the board's native interface
 *   2. Write a small text file and read it back byte-for-byte
 *   3. Write a JPEG-sized buffer (32 KB) and verify size
 *   4. Write a file with a booking_id in the filename and verify it exists
 *   5. Verify the date-directory structure (capture/YYYY/MM/DD/)
 *   6. Clean up all test files and unmount
 *
 * Risks covered:
 *   R2-002: SD write failure corrupts evidence — this test is the manual gate
 *           confirming the write path works on real hardware before any SD
 *           driver or pin-map change lands in main.
 *
 * Expected serial output:
 *   [test_sd_write] STARTING 6 TESTS...
 *   TEST(test_sd_write, test_sd_mount_succeeds) PASS
 *   TEST(test_sd_write, test_sd_write_read_verify) PASS
 *   TEST(test_sd_write, test_sd_write_jpeg_sized_file) PASS
 *   TEST(test_sd_write, test_sd_filename_with_booking_id) PASS
 *   TEST(test_sd_write, test_sd_date_directory_structure) PASS
 *   TEST(test_sd_write, test_sd_cleanup_and_unmount) PASS
 *   [test_sd_write] 6 tests, 0 failures
 */

#include <unity.h>
#include <Arduino.h>
#include <FS.h>
#include <driver/gpio.h>

// Board-specific SD include
#include "../../src/config.h"   // Pulls board_ai_thinker.h or board_tcamera_plus.h

#if HAS_SD_MMC
  #include <SD_MMC.h>
  #define SD_FS         SD_MMC
  #define SD_MOUNT_PATH "/sdcard"
#elif HAS_SD_SPI
  #include <SD.h>
  #include <SPI.h>
  static SPIClass s_spi(HSPI);
  #define SD_FS         SD
  #define SD_MOUNT_PATH ""
#else
  #error "No SD support on this board"
#endif

// ── Test paths ───────────────────────────────────────────────────────────────
#define TEST_DIR        SD_MOUNT_PATH "/test_sd_write"
#define TEST_TEXT_FILE  SD_MOUNT_PATH "/test_sd_write/text_verify.txt"
#define TEST_JPEG_FILE  SD_MOUNT_PATH "/test_sd_write/jpeg_32k.jpg"
#define TEST_BKG_FILE   SD_MOUNT_PATH "/test_sd_write/12-30-00_cam-test_BKG-EMBED.jpg"
#define TEST_DATE_DIR   SD_MOUNT_PATH "/test_sd_write/capture/2026/04/15"
#define TEST_DATE_FILE  SD_MOUNT_PATH "/test_sd_write/capture/2026/04/15/12-30-00_cam-test.jpg"

static const char* TEST_TEXT_PAYLOAD =
    "LimeLocker-Cam SD test payload 1234567890\n"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ\n"
    "abcdefghijklmnopqrstuvwxyz\n";

static bool s_mounted = false;

// ── setUp / tearDown ─────────────────────────────────────────────────────────
void setUp(void) {}
void tearDown(void) {}

// ────────────────────────────────────────────────────────────────────────────
// Test 1: Mount SD card
// ────────────────────────────────────────────────────────────────────────────
void test_sd_mount_succeeds(void) {
#if HAS_SD_MMC
    // E2: SPI bus reset before mount (mirrors sd_writer.cpp:sd_mount)
    gpio_reset_pin((gpio_num_t)PIN_SD_DATA);
    gpio_reset_pin((gpio_num_t)PIN_SD_CLK);
    gpio_reset_pin((gpio_num_t)PIN_SD_CMD);
    delay(100);

    bool ok = SD_MMC.begin("/sdcard", /*mode1bit=*/true);
    TEST_ASSERT_TRUE_MESSAGE(ok, "SD_MMC.begin() failed — check card is inserted and GPIO2/14/15");

#elif HAS_SD_SPI
    s_spi.begin(SPI_SCLK, SPI_MISO, SPI_MOSI, PIN_SD_CS);
    bool ok = SD.begin(PIN_SD_CS, s_spi);
    TEST_ASSERT_TRUE_MESSAGE(ok, "SD.begin() SPI failed — check CS/MOSI/MISO/CLK pins");
#endif

    uint64_t total = SD_FS.totalBytes();
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, (int)total, "SD card reports 0 bytes — may be unformatted");

    Serial.printf("[SD] Mounted: %lluMB total\n", total / (1024 * 1024));
    s_mounted = true;

    // Create test working directory
    SD_FS.mkdir(TEST_DIR);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 2: Write text → read back → verify byte-for-byte
// ────────────────────────────────────────────────────────────────────────────
void test_sd_write_read_verify(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mounted, "SD not mounted — test_sd_mount_succeeds must pass first");

    // Write
    File f = SD_FS.open(TEST_TEXT_FILE, FILE_WRITE);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot open " TEST_TEXT_FILE " for write");

    size_t payload_len = strlen(TEST_TEXT_PAYLOAD);
    size_t written = f.write((const uint8_t*)TEST_TEXT_PAYLOAD, payload_len);
    f.close();

    TEST_ASSERT_EQUAL_MESSAGE(payload_len, written, "Write size mismatch");

    // Read back
    f = SD_FS.open(TEST_TEXT_FILE, FILE_READ);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot open " TEST_TEXT_FILE " for read after write");

    char read_buf[256] = {0};
    size_t read_len = f.read((uint8_t*)read_buf, sizeof(read_buf) - 1);
    f.close();

    TEST_ASSERT_EQUAL_MESSAGE(payload_len, read_len, "Read size mismatch");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(TEST_TEXT_PAYLOAD, read_buf,
        "Read-back content does not match written content — SD write/read corrupted");
}

// ────────────────────────────────────────────────────────────────────────────
// Test 3: Write a JPEG-sized buffer (32 KB) — simulates a real capture save
// ────────────────────────────────────────────────────────────────────────────
void test_sd_write_jpeg_sized_file(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mounted, "SD not mounted");

    const size_t JPEG_SIZE = 32 * 1024;  // 32 KB — representative of a real UXGA JPEG

    // Allocate in heap (PSRAM not required for test)
    uint8_t* buf = (uint8_t*)malloc(JPEG_SIZE);
    TEST_ASSERT_NOT_NULL_MESSAGE(buf, "malloc failed for 32KB test buffer");

    // Simulate JPEG: SOI header + fill + EOI footer
    memset(buf, 0xAA, JPEG_SIZE);
    buf[0] = 0xFF; buf[1] = 0xD8;                    // SOI
    buf[JPEG_SIZE - 2] = 0xFF; buf[JPEG_SIZE - 1] = 0xD9;  // EOI

    File f = SD_FS.open(TEST_JPEG_FILE, FILE_WRITE);
    if (!f) { free(buf); TEST_FAIL_MESSAGE("Cannot open " TEST_JPEG_FILE " for write"); }

    size_t written = f.write(buf, JPEG_SIZE);
    f.close();
    free(buf);

    TEST_ASSERT_EQUAL_MESSAGE(JPEG_SIZE, written, "JPEG write size mismatch — possible SD full or write error");

    // Verify file size via stat
    File check = SD_FS.open(TEST_JPEG_FILE, FILE_READ);
    TEST_ASSERT_TRUE_MESSAGE(check, "Cannot open " TEST_JPEG_FILE " to verify size");
    size_t file_size = check.size();
    check.close();
    TEST_ASSERT_EQUAL_MESSAGE(JPEG_SIZE, file_size, "File size on SD does not match written size");

    Serial.printf("[SD] 32KB JPEG write OK: %u bytes verified\n", (unsigned)file_size);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 4: Write file with booking_id embedded in filename
//         Mirrors sd_writer_save() filename format: HH-MM-SS_cam-id_booking-id.jpg
// ────────────────────────────────────────────────────────────────────────────
void test_sd_filename_with_booking_id(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mounted, "SD not mounted");

    // Write a tiny placeholder (1 byte) — we're testing filename existence, not content
    File f = SD_FS.open(TEST_BKG_FILE, FILE_WRITE);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot create file with booking_id in name: " TEST_BKG_FILE);
    f.write((uint8_t)0xFF);  // Single byte placeholder
    f.close();

    // Verify it exists and is readable
    TEST_ASSERT_TRUE_MESSAGE(SD_FS.exists(TEST_BKG_FILE),
        "File with booking_id in name not found after write: " TEST_BKG_FILE);

    // Verify the filename contains the booking_id substring
    File found = SD_FS.open(TEST_BKG_FILE, FILE_READ);
    TEST_ASSERT_TRUE_MESSAGE(found, "Cannot re-open file with booking_id");
    String name = found.name();
    found.close();

    TEST_ASSERT_TRUE_MESSAGE(name.indexOf("BKG-EMBED") >= 0,
        "booking_id 'BKG-EMBED' not found in filename — filename format broken");
    TEST_ASSERT_TRUE_MESSAGE(name.endsWith(".jpg"),
        "Filename does not end with .jpg");

    Serial.printf("[SD] booking_id filename OK: %s\n", name.c_str());
}

// ────────────────────────────────────────────────────────────────────────────
// Test 5: Date directory structure — capture/YYYY/MM/DD/ must be createable
//         Mirrors sd_writer_save() directory creation logic
// ────────────────────────────────────────────────────────────────────────────
void test_sd_date_directory_structure(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mounted, "SD not mounted");

    // Create the full hierarchy (mirrors the 3 mkdir calls in sd_writer_save)
    SD_FS.mkdir(SD_MOUNT_PATH "/test_sd_write/capture");
    SD_FS.mkdir(SD_MOUNT_PATH "/test_sd_write/capture/2026");
    SD_FS.mkdir(SD_MOUNT_PATH "/test_sd_write/capture/2026/04");
    SD_FS.mkdir(TEST_DATE_DIR);

    TEST_ASSERT_TRUE_MESSAGE(SD_FS.exists(TEST_DATE_DIR),
        "Date directory capture/2026/04/15 does not exist after mkdir");

    // Write a file inside the date directory
    File f = SD_FS.open(TEST_DATE_FILE, FILE_WRITE);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot create file inside date directory " TEST_DATE_DIR);
    f.write((uint8_t)0xFF);
    f.close();

    TEST_ASSERT_TRUE_MESSAGE(SD_FS.exists(TEST_DATE_FILE),
        "File not found inside date directory after write");

    Serial.printf("[SD] Date directory structure OK: %s\n", TEST_DATE_DIR);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 6: Clean up all test files and unmount cleanly
// ────────────────────────────────────────────────────────────────────────────
void test_sd_cleanup_and_unmount(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mounted, "SD not mounted");

    // Delete test files
    SD_FS.remove(TEST_TEXT_FILE);
    SD_FS.remove(TEST_JPEG_FILE);
    SD_FS.remove(TEST_BKG_FILE);
    SD_FS.remove(TEST_DATE_FILE);

    // Verify they're gone
    TEST_ASSERT_FALSE_MESSAGE(SD_FS.exists(TEST_TEXT_FILE), "text file still exists after remove");
    TEST_ASSERT_FALSE_MESSAGE(SD_FS.exists(TEST_JPEG_FILE), "JPEG file still exists after remove");
    TEST_ASSERT_FALSE_MESSAGE(SD_FS.exists(TEST_BKG_FILE),  "booking_id file still exists after remove");

    // Unmount
#if HAS_SD_MMC
    SD_MMC.end();
#elif HAS_SD_SPI
    SD.end();
#endif
    s_mounted = false;

    Serial.printf("[SD] Cleanup and unmount OK\n");
}

// ────────────────────────────────────────────────────────────────────────────
// Entry point (Arduino framework: use setup() + empty loop())
// ────────────────────────────────────────────────────────────────────────────
void setup(void) {
    Serial.begin(115200);
    delay(500);  // Let serial settle before test output starts

    UNITY_BEGIN();
    RUN_TEST(test_sd_mount_succeeds);
    RUN_TEST(test_sd_write_read_verify);
    RUN_TEST(test_sd_write_jpeg_sized_file);
    RUN_TEST(test_sd_filename_with_booking_id);
    RUN_TEST(test_sd_date_directory_structure);
    RUN_TEST(test_sd_cleanup_and_unmount);
    UNITY_END();
}

void loop(void) {}
