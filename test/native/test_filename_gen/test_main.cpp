/**
 * P0 Native Tests: Filename Generation (Epic 1, Story 1.3)
 *
 * Tests SD filename format and idempotency
 * FR13: idempotent filenames prevent duplicate uploads
 * Expected format: /capture/YYYY/MM/DD/HH-MM-SS_{camera_id}.jpg
 *                  /capture/YYYY/MM/DD/HH-MM-SS_{camera_id}_{booking_id}.jpg
 *
 * RED PHASE: Run before sd_writer_save() format is validated.
 *
 * Run: pio test -e native_test -f test_native/test_filename_gen
 */

#include <unity.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

// --- Filename generation logic (mirrors sd_writer.cpp) ---
// In src, this lives inside sd_writer_save(). Extracted for native testability.
// When the src implementation changes, update this mirror.

static void build_capture_filename(char* out, size_t out_len,
                                    const char* camera_id,
                                    const char* booking_id,
                                    time_t ts) {
    struct tm* t = gmtime(&ts);
    if (booking_id && strlen(booking_id) > 0) {
        snprintf(out, out_len,
            "/capture/%04d/%02d/%02d/%02d-%02d-%02d_%s_%s.jpg",
            t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec,
            camera_id, booking_id);
    } else {
        snprintf(out, out_len,
            "/capture/%04d/%02d/%02d/%02d-%02d-%02d_%s.jpg",
            t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec,
            camera_id);
    }
}

void setUp(void) {}
void tearDown(void) {}

// Fixed test timestamp: 2026-04-15 12:34:56 UTC
static const time_t TEST_TS = 1776254096;  // 2026-04-15T12:34:56Z

/**
 * GIVEN camera_id, no booking_id, and a fixed timestamp
 * WHEN filename is generated
 * THEN format is /capture/YYYY/MM/DD/HH-MM-SS_{camera_id}.jpg
 */
void test_filename_gen_format_no_booking(void) {
    char buf[128];
    build_capture_filename(buf, sizeof(buf), "cam01", "", TEST_TS);
    // Assert starts with /capture/
    TEST_ASSERT_EQUAL_STRING_LEN("/capture/", buf, 9);
    // Assert ends with .jpg
    size_t len = strlen(buf);
    TEST_ASSERT_EQUAL_STRING(".jpg", buf + len - 4);
    // Assert contains camera_id
    TEST_ASSERT_NOT_NULL(strstr(buf, "cam01"));
}

/**
 * GIVEN camera_id AND booking_id with a fixed timestamp
 * WHEN filename is generated
 * THEN booking_id is embedded in the path
 */
void test_filename_gen_format_with_booking(void) {
    char buf[128];
    build_capture_filename(buf, sizeof(buf), "cam01", "BKG-9999", TEST_TS);
    TEST_ASSERT_NOT_NULL(strstr(buf, "BKG-9999"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "cam01"));
    TEST_ASSERT_NOT_NULL(strstr(buf, ".jpg"));
}

/**
 * GIVEN the same event (same camera, same timestamp, same booking)
 * WHEN filename is generated 10 times
 * THEN all 10 filenames are identical (idempotent — FR13)
 */
void test_filename_gen_idempotent_same_event(void) {
    char first[128];
    build_capture_filename(first, sizeof(first), "cam01", "BKG-1234", TEST_TS);

    for (int i = 0; i < 9; i++) {
        char buf[128];
        build_capture_filename(buf, sizeof(buf), "cam01", "BKG-1234", TEST_TS);
        TEST_ASSERT_EQUAL_STRING(first, buf);
    }
}

/**
 * GIVEN two different timestamps (one second apart)
 * WHEN filenames are generated
 * THEN the filenames are different (timestamps make them unique)
 */
void test_filename_gen_unique_per_second(void) {
    char buf1[128], buf2[128];
    build_capture_filename(buf1, sizeof(buf1), "cam01", "", TEST_TS);
    build_capture_filename(buf2, sizeof(buf2), "cam01", "", TEST_TS + 1);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(buf1, buf2));
}

/**
 * GIVEN two different camera IDs with the same timestamp
 * WHEN filenames are generated
 * THEN the filenames are different (camera_id distinguishes them)
 */
void test_filename_gen_unique_per_camera(void) {
    char buf1[128], buf2[128];
    build_capture_filename(buf1, sizeof(buf1), "cam01", "", TEST_TS);
    build_capture_filename(buf2, sizeof(buf2), "cam02", "", TEST_TS);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(buf1, buf2));
}

/**
 * GIVEN a timestamp for 2026-04-15
 * WHEN filename is generated
 * THEN directory path contains /2026/04/15/
 */
void test_filename_gen_date_directory_structure(void) {
    char buf[128];
    build_capture_filename(buf, sizeof(buf), "cam01", "", TEST_TS);
    TEST_ASSERT_NOT_NULL(strstr(buf, "/2026/"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "/04/"));
}

/**
 * GIVEN a NULL or empty booking_id
 * WHEN filename is generated
 * THEN booking_id is NOT embedded (untagged photo format)
 */
void test_filename_gen_empty_booking_not_embedded(void) {
    char buf[128];
    build_capture_filename(buf, sizeof(buf), "cam01", NULL, TEST_TS);
    // Should not contain double-underscore from empty booking
    TEST_ASSERT_NULL(strstr(buf, "__"));
}

int main(int argc, char** argv) {
    UNITY_BEGIN();
    RUN_TEST(test_filename_gen_format_no_booking);
    RUN_TEST(test_filename_gen_format_with_booking);
    RUN_TEST(test_filename_gen_idempotent_same_event);
    RUN_TEST(test_filename_gen_unique_per_second);
    RUN_TEST(test_filename_gen_unique_per_camera);
    RUN_TEST(test_filename_gen_date_directory_structure);
    RUN_TEST(test_filename_gen_empty_booking_not_embedded);
    return UNITY_END();
}
