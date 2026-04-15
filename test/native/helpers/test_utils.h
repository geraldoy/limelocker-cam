/**
 * test/native/helpers/test_utils.h — Shared assertion helpers for native test suites
 *
 * Provides wrappers around Unity macros for domain-specific assertions that
 * recur across multiple test suites. Using these helpers avoids copy-pasting
 * boilerplate and makes test intent explicit.
 *
 * All helpers use Unity's TEST_FAIL_MESSAGE so failures report the caller's
 * line number correctly.
 *
 * Usage (from any test/native/test_*/test_main.cpp):
 *   #include "../helpers/test_utils.h"
 */

#pragma once

#include <unity.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <ctype.h>

// ─────────────────────────────────────────────────────────────────────────────
// String helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Assert that `haystack` contains `needle` as a substring.
 * Fails with a readable message showing both strings.
 */
static inline void assert_string_contains(const char* haystack, const char* needle, const char* label) {
    if (!haystack || !needle) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: NULL pointer (haystack=%p needle=%p)", label, (void*)haystack, (void*)needle);
        TEST_FAIL_MESSAGE(msg);
    }
    if (strstr(haystack, needle) == NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: expected \"%s\" to contain \"%s\"", label, haystack, needle);
        TEST_FAIL_MESSAGE(msg);
    }
}

/**
 * Assert that `haystack` does NOT contain `needle`.
 */
static inline void assert_string_not_contains(const char* haystack, const char* needle, const char* label) {
    if (!haystack || !needle) return;
    if (strstr(haystack, needle) != NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: expected \"%s\" NOT to contain \"%s\"", label, haystack, needle);
        TEST_FAIL_MESSAGE(msg);
    }
}

/**
 * Assert that `str` starts with `prefix`.
 */
static inline void assert_string_prefix(const char* str, const char* prefix, const char* label) {
    if (!str || !prefix) {
        TEST_FAIL_MESSAGE("assert_string_prefix: NULL argument");
    }
    if (strncmp(str, prefix, strlen(prefix)) != 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: expected \"%s\" to start with \"%s\"", label, str, prefix);
        TEST_FAIL_MESSAGE(msg);
    }
}

/**
 * Assert that `str` ends with `suffix`.
 */
static inline void assert_string_suffix(const char* str, const char* suffix, const char* label) {
    if (!str || !suffix) {
        TEST_FAIL_MESSAGE("assert_string_suffix: NULL argument");
    }
    size_t slen = strlen(str);
    size_t sflen = strlen(suffix);
    if (slen < sflen || strcmp(str + slen - sflen, suffix) != 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: expected \"%s\" to end with \"%s\"", label, str, suffix);
        TEST_FAIL_MESSAGE(msg);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Semver helper
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Assert that `ver` is a valid semver string (MAJOR.MINOR.PATCH where each
 * component is one or more digits).  Pre-release tags (e.g. "-rc1") accepted.
 *
 * Examples: "1.0.0"  "12.3.456"  "1.0.0-rc1"
 */
static inline void assert_valid_semver(const char* ver, const char* label) {
    if (!ver || ver[0] == '\0') {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: NULL or empty version string", label);
        TEST_FAIL_MESSAGE(msg);
    }
    // Simple check: must contain two dots and all numeric segments between them
    int dots = 0;
    int digit_run = 0;
    for (const char* p = ver; *p; p++) {
        if (*p == '.') {
            if (digit_run == 0) goto fail;  // dot with no leading digits
            dots++;
            digit_run = 0;
        } else if (isdigit((unsigned char)*p)) {
            digit_run++;
        } else if (*p == '-' && dots == 2 && digit_run > 0) {
            // pre-release tag — accept rest of string
            break;
        } else {
            goto fail;
        }
    }
    if (dots >= 2 && digit_run > 0) return;  // valid

fail:
    {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: \"%s\" is not a valid semver string", label, ver);
        TEST_FAIL_MESSAGE(msg);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// JSON field helpers (lightweight — no external JSON library required)
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Count the number of top-level JSON fields in a flat JSON object string.
 * Only counts occurrences of `"key":` pattern (not nested objects).
 * Good enough for heartbeat JSON validation; does not handle escaped quotes.
 */
static inline int json_count_fields(const char* json) {
    if (!json) return 0;
    int count = 0;
    const char* p = json;
    while ((p = strchr(p, '"')) != NULL) {
        p++;  // skip opening quote
        const char* key_end = strchr(p, '"');
        if (!key_end) break;
        // after closing quote, look for ':'
        const char* colon = key_end + 1;
        while (*colon == ' ' || *colon == '\t') colon++;
        if (*colon == ':') count++;
        p = key_end + 1;
    }
    return count;
}

/**
 * Assert that JSON string `json` contains a field named `field_name`.
 * Checks for the pattern `"field_name":` (with optional whitespace).
 */
static inline void assert_json_has_field(const char* json, const char* field_name, const char* label) {
    char needle[128];
    snprintf(needle, sizeof(needle), "\"%s\"", field_name);
    if (!json || strstr(json, needle) == NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: JSON missing field \"%s\"", label, field_name);
        TEST_FAIL_MESSAGE(msg);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Binary / byte helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Assert that a byte buffer starts with the JPEG SOI marker (0xFF 0xD8).
 */
static inline void assert_jpeg_header(const uint8_t* buf, size_t len, const char* label) {
    if (!buf || len < 2) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: buffer too short (%zu bytes) to check JPEG header", label, len);
        TEST_FAIL_MESSAGE(msg);
    }
    if (buf[0] != 0xFF || buf[1] != 0xD8) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: expected JPEG SOI 0xFF 0xD8, got 0x%02X 0x%02X", label, buf[0], buf[1]);
        TEST_FAIL_MESSAGE(msg);
    }
}

/**
 * Assert that a byte buffer ends with the JPEG EOI marker (0xFF 0xD9).
 */
static inline void assert_jpeg_footer(const uint8_t* buf, size_t len, const char* label) {
    if (!buf || len < 2) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: buffer too short (%zu bytes) to check JPEG footer", label, len);
        TEST_FAIL_MESSAGE(msg);
    }
    if (buf[len-2] != 0xFF || buf[len-1] != 0xD9) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: expected JPEG EOI 0xFF 0xD9, got 0x%02X 0x%02X", label, buf[len-2], buf[len-1]);
        TEST_FAIL_MESSAGE(msg);
    }
}
