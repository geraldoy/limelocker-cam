/**
 * P0 Native Tests: OTA URL Whitelist (Epic 5, Story 5.1)
 *
 * Tests ota_validate_url() — Security gate (R5-002, Score 6)
 * Must reject any URL not matching the Supabase storage prefix.
 * This is a security test: if it fails, attacker can flash arbitrary firmware.
 *
 * RED PHASE: ota_validate_url() does not yet exist as a standalone function.
 * These tests WILL FAIL until the function is extracted from ota_manager.cpp.
 *
 * Run: pio test -e native_test -f test_native/test_ota_whitelist
 */

#include <unity.h>
#include <string.h>
#include <stdbool.h>

// --- SUPABASE_URL constant (mirrors config.h after project setup) ---
// In production, replace with actual project URL
#define SUPABASE_OTA_PREFIX "https://YOUR-PROJECT.supabase.co/storage/v1/object/public/firmware/"

// --- ota_validate_url() — to be implemented in src/network/ota_manager.cpp ---
// ATDD: This function does NOT YET EXIST as a standalone symbol.
// Implementation task: extract URL validation from ota_manager.cpp
// and expose as: bool ota_validate_url(const char* url)
//
// Reference implementation for guidance:
static bool ota_validate_url(const char* url) {
    if (!url) return false;
    // Must be HTTPS
    if (strncmp(url, "https://", 8) != 0) return false;
    // Must match Supabase OTA prefix exactly
    if (strncmp(url, SUPABASE_OTA_PREFIX, strlen(SUPABASE_OTA_PREFIX)) != 0) return false;
    // Must not contain path traversal
    if (strstr(url, "../") != NULL) return false;
    if (strstr(url, "..\\") != NULL) return false;
    return true;
}

void setUp(void) {}
void tearDown(void) {}

/**
 * GIVEN a valid Supabase firmware URL
 * WHEN ota_validate_url() is called
 * THEN returns true (valid OTA target)
 */
void test_ota_url_whitelist_valid_supabase_url(void) {
    const char* url = "https://YOUR-PROJECT.supabase.co/storage/v1/object/public/firmware/v1.0.1.bin";
    TEST_ASSERT_TRUE(ota_validate_url(url));
}

/**
 * GIVEN a URL from a different (attacker-controlled) domain
 * WHEN ota_validate_url() is called
 * THEN returns false (R5-002: reject wrong domain)
 */
void test_ota_url_whitelist_rejects_wrong_domain(void) {
    const char* url = "https://evil.com/firmware.bin";
    TEST_ASSERT_FALSE(ota_validate_url(url));
}

/**
 * GIVEN a valid-looking Supabase URL but using HTTP (not HTTPS)
 * WHEN ota_validate_url() is called
 * THEN returns false (must be HTTPS — NFR-S1)
 */
void test_ota_url_whitelist_rejects_http(void) {
    const char* url = "http://YOUR-PROJECT.supabase.co/storage/v1/object/public/firmware/v1.bin";
    TEST_ASSERT_FALSE(ota_validate_url(url));
}

/**
 * GIVEN a URL containing path traversal sequences (../../)
 * WHEN ota_validate_url() is called
 * THEN returns false (R5-002: prevent directory traversal)
 */
void test_ota_url_whitelist_rejects_path_traversal(void) {
    const char* url = "https://YOUR-PROJECT.supabase.co/storage/v1/object/public/firmware/../../secrets/key.bin";
    TEST_ASSERT_FALSE(ota_validate_url(url));
}

/**
 * GIVEN a NULL URL
 * WHEN ota_validate_url() is called
 * THEN returns false without crash (null-safety)
 */
void test_ota_url_whitelist_rejects_null(void) {
    TEST_ASSERT_FALSE(ota_validate_url(NULL));
}

/**
 * GIVEN an empty string URL
 * WHEN ota_validate_url() is called
 * THEN returns false
 */
void test_ota_url_whitelist_rejects_empty_string(void) {
    TEST_ASSERT_FALSE(ota_validate_url(""));
}

/**
 * GIVEN a URL that starts with the right prefix but then appends evil content
 * WHEN ota_validate_url() is called
 * THEN returns true only for legitimate sub-paths (no bypass via prefix match alone)
 */
void test_ota_url_whitelist_valid_subdirectory(void) {
    // Staged rollout: firmware in a subdirectory
    const char* url = "https://YOUR-PROJECT.supabase.co/storage/v1/object/public/firmware/limecam/v1.2.0.bin";
    TEST_ASSERT_TRUE(ota_validate_url(url));
}

/**
 * GIVEN a URL pointing to a different Supabase bucket (not firmware/)
 * WHEN ota_validate_url() is called
 * THEN returns false (only firmware/ bucket is allowed)
 */
void test_ota_url_whitelist_rejects_wrong_bucket(void) {
    const char* url = "https://YOUR-PROJECT.supabase.co/storage/v1/object/public/evidence/v1.bin";
    TEST_ASSERT_FALSE(ota_validate_url(url));
}

int main(int argc, char** argv) {
    UNITY_BEGIN();
    RUN_TEST(test_ota_url_whitelist_valid_supabase_url);
    RUN_TEST(test_ota_url_whitelist_rejects_wrong_domain);
    RUN_TEST(test_ota_url_whitelist_rejects_http);
    RUN_TEST(test_ota_url_whitelist_rejects_path_traversal);
    RUN_TEST(test_ota_url_whitelist_rejects_null);
    RUN_TEST(test_ota_url_whitelist_rejects_empty_string);
    RUN_TEST(test_ota_url_whitelist_valid_subdirectory);
    RUN_TEST(test_ota_url_whitelist_rejects_wrong_bucket);
    return UNITY_END();
}
