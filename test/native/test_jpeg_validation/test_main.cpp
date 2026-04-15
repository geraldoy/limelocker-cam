/**
 * P0 Native Tests: JPEG Validation (R1-001 — Score 9)
 *
 * Tests validate_jpeg() logic from src/camera/camera_driver.cpp
 * Risk: 5-8% of UXGA frames silently corrupt — must catch ALL corruption
 *
 * RED PHASE: Run before validate_jpeg() edge cases are fully hardened.
 *
 * Run: pio test -e native_test -f test_native/test_jpeg_validation
 */

#include <unity.h>
#include <stdint.h>
#include <string.h>

// Pull in just the JPEG logic — config.h needs UNIT_TEST-safe constants
#define UXGA_MIN_SIZE 15000
static const int MAX_RETRIES = 3;

// --- Inline validate_jpeg (mirrors src/camera/camera_driver.cpp:115) ---
// Extracted here to avoid pulling in ESP camera SDK headers.
// When implementation changes, update this mirror accordingly.
static bool validate_jpeg(const uint8_t* buf, size_t len) {
    if (len < UXGA_MIN_SIZE) return false;
    if (buf[0] != 0xFF || buf[1] != 0xD8 || buf[2] != 0xFF) return false;
    if (buf[len - 2] != 0xFF || buf[len - 1] != 0xD9) return false;
    return true;
}

// --- SVGA fallback counter mirror ---
static int s_uxga_fail_count = 0;
static bool s_using_svga = false;

static bool capture_with_fallback(const uint8_t* buf, size_t len) {
    if (!validate_jpeg(buf, len)) {
        s_uxga_fail_count++;
        if (s_uxga_fail_count >= MAX_RETRIES) {
            s_using_svga = true;
        }
        return false;
    }
    return true;
}

// ============================================================
// Test helpers: build valid and corrupt JPEG buffers
// ============================================================

static void make_valid_jpeg(uint8_t* buf, size_t len) {
    memset(buf, 0xAB, len);       // Fill with dummy data
    buf[0] = 0xFF; buf[1] = 0xD8; buf[2] = 0xFF;  // Valid header
    buf[len-2] = 0xFF; buf[len-1] = 0xD9;          // Valid footer
}

void setUp(void) {
    s_uxga_fail_count = 0;
    s_using_svga = false;
}
void tearDown(void) {}

// ============================================================
// P0 Tests
// ============================================================

/**
 * GIVEN a JPEG buffer with valid header, footer, and size ≥15KB
 * WHEN validate_jpeg() is called
 * THEN it returns true
 */
void test_jpeg_validate_valid(void) {
    const size_t len = 20000;  // >15KB
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    TEST_ASSERT_TRUE(validate_jpeg(buf, len));
}

/**
 * GIVEN a JPEG buffer with size < 15KB (UXGA_MIN_SIZE)
 * WHEN validate_jpeg() is called
 * THEN it returns false (R1-001: size guard)
 */
void test_jpeg_validate_corrupt_size(void) {
    const size_t len = 14999;  // One byte under minimum
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    TEST_ASSERT_FALSE(validate_jpeg(buf, len));
}

/**
 * GIVEN a JPEG buffer with wrong header bytes (not 0xFF 0xD8 0xFF)
 * WHEN validate_jpeg() is called
 * THEN it returns false (R1-001: header guard)
 */
void test_jpeg_validate_bad_header(void) {
    const size_t len = 20000;
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    buf[0] = 0x00;  // Corrupt first byte
    TEST_ASSERT_FALSE(validate_jpeg(buf, len));
}

/**
 * GIVEN a JPEG buffer with wrong second header byte
 * WHEN validate_jpeg() is called
 * THEN it returns false (second byte must be 0xD8)
 */
void test_jpeg_validate_bad_header_second_byte(void) {
    const size_t len = 20000;
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    buf[1] = 0xAA;  // Corrupt second byte
    TEST_ASSERT_FALSE(validate_jpeg(buf, len));
}

/**
 * GIVEN a JPEG buffer with missing end-of-image marker (0xFF 0xD9)
 * WHEN validate_jpeg() is called
 * THEN it returns false (R1-001: footer guard)
 */
void test_jpeg_validate_bad_footer(void) {
    const size_t len = 20000;
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    buf[len-1] = 0x00;  // Corrupt last byte
    TEST_ASSERT_FALSE(validate_jpeg(buf, len));
}

/**
 * GIVEN a JPEG buffer with corrupt footer first byte
 * WHEN validate_jpeg() is called
 * THEN it returns false
 */
void test_jpeg_validate_bad_footer_first_byte(void) {
    const size_t len = 20000;
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    buf[len-2] = 0x00;  // Corrupt second-to-last byte
    TEST_ASSERT_FALSE(validate_jpeg(buf, len));
}

/**
 * GIVEN exactly 3 consecutive UXGA validation failures
 * WHEN capture_with_fallback() is called on each
 * THEN s_using_svga_fallback becomes true on the 3rd failure (FR: SVGA fallback)
 */
void test_jpeg_svga_fallback_activates_after_3_fails(void) {
    const size_t len = 14000;  // Too small — will fail validation
    uint8_t buf[len];
    memset(buf, 0, len);

    TEST_ASSERT_FALSE(capture_with_fallback(buf, len));
    TEST_ASSERT_FALSE(s_using_svga);  // Not yet

    TEST_ASSERT_FALSE(capture_with_fallback(buf, len));
    TEST_ASSERT_FALSE(s_using_svga);  // Not yet

    TEST_ASSERT_FALSE(capture_with_fallback(buf, len));
    TEST_ASSERT_TRUE(s_using_svga);   // Now activated on 3rd fail
}

/**
 * GIVEN a previous SVGA fallback scenario
 * WHEN a valid JPEG arrives after fallback
 * THEN validate_jpeg returns true (fallback doesn't permanently block valid frames)
 */
void test_jpeg_valid_after_svga_fallback(void) {
    const size_t bad_len = 14000;
    uint8_t bad_buf[bad_len];
    memset(bad_buf, 0, bad_len);

    // Trigger 3 fails
    capture_with_fallback(bad_buf, bad_len);
    capture_with_fallback(bad_buf, bad_len);
    capture_with_fallback(bad_buf, bad_len);
    TEST_ASSERT_TRUE(s_using_svga);

    // Valid frame should still validate true
    const size_t good_len = 20000;
    uint8_t good_buf[good_len];
    make_valid_jpeg(good_buf, good_len);
    TEST_ASSERT_TRUE(validate_jpeg(good_buf, good_len));
}

/**
 * GIVEN a buffer exactly at UXGA_MIN_SIZE boundary (15000 bytes)
 * WHEN validate_jpeg() is called with valid header/footer
 * THEN it returns true (boundary condition: inclusive)
 */
void test_jpeg_boundary_exact_min_size(void) {
    const size_t len = UXGA_MIN_SIZE;
    uint8_t buf[len];
    make_valid_jpeg(buf, len);
    TEST_ASSERT_TRUE(validate_jpeg(buf, len));
}

int main(int argc, char** argv) {
    UNITY_BEGIN();
    RUN_TEST(test_jpeg_validate_valid);
    RUN_TEST(test_jpeg_validate_corrupt_size);
    RUN_TEST(test_jpeg_validate_bad_header);
    RUN_TEST(test_jpeg_validate_bad_header_second_byte);
    RUN_TEST(test_jpeg_validate_bad_footer);
    RUN_TEST(test_jpeg_validate_bad_footer_first_byte);
    RUN_TEST(test_jpeg_svga_fallback_activates_after_3_fails);
    RUN_TEST(test_jpeg_valid_after_svga_fallback);
    RUN_TEST(test_jpeg_boundary_exact_min_size);
    return UNITY_END();
}
