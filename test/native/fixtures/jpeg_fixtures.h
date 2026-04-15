/**
 * test/native/fixtures/jpeg_fixtures.h — JPEG test data for native test suites
 *
 * Provides constants and builder helpers for JPEG-related tests. Tests that
 * validate JPEG integrity logic (test_jpeg_validation) or camera capture
 * pipelines can use these rather than constructing raw byte arrays inline.
 *
 * No actual image data is stored here — just minimal byte sequences sufficient
 * to exercise header/footer/size validation logic. These are NOT real JPEGs
 * that could be decoded; they only satisfy structural invariants.
 *
 * Usage:
 *   #include "../fixtures/jpeg_fixtures.h"
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

// ─────────────────────────────────────────────────────────────────────────────
// JPEG structural constants
// ─────────────────────────────────────────────────────────────────────────────

// Minimum size threshold — below this a frame is considered corrupt
#define JPEG_FIX_MIN_SIZE_BYTES  15000

// Canonical sizes used across tests
#define JPEG_SIZE_VALID           32000   // clearly above threshold
#define JPEG_SIZE_BOUNDARY        15000   // exactly at threshold (boundary test)
#define JPEG_SIZE_BELOW_BOUNDARY  14999   // one byte below (should fail)
#define JPEG_SIZE_CORRUPT_SMALL    5000   // clearly below (definitely corrupt)

// JPEG start/end markers
static const uint8_t JPEG_SOI[2] = { 0xFF, 0xD8 };
static const uint8_t JPEG_EOI[2] = { 0xFF, 0xD9 };

// Bad header / footer bytes (not a valid JPEG marker)
static const uint8_t JPEG_BAD_HEADER[2] = { 0x00, 0x00 };
static const uint8_t JPEG_BAD_FOOTER[2] = { 0x00, 0x00 };

// ─────────────────────────────────────────────────────────────────────────────
// Capture result type mirror (must match src/camera/camera_driver.h)
// ─────────────────────────────────────────────────────────────────────────────
#ifndef CAPTURE_RESULT_T_DEFINED
#define CAPTURE_RESULT_T_DEFINED
typedef struct {
    uint8_t* buf;
    size_t   len;
    int64_t  captured_at;  // Unix timestamp seconds
    uint8_t  door;
    char     camera_id[32];
    char     booking_id[32];
} capture_result_t;
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Builder helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Allocate a synthetic valid JPEG buffer of `size` bytes.
 * Caller must free() the returned pointer.
 *
 * The buffer has correct SOI (0xFF 0xD8) and EOI (0xFF 0xD9) markers;
 * interior bytes are filled with 0xAA.
 */
static inline uint8_t* jpeg_alloc_valid(size_t size) {
    if (size < 4) return NULL;
    uint8_t* buf = (uint8_t*)malloc(size);
    if (!buf) return NULL;
    memset(buf, 0xAA, size);
    buf[0] = 0xFF; buf[1] = 0xD8;            // SOI
    buf[size-2] = 0xFF; buf[size-1] = 0xD9;  // EOI
    return buf;
}

/**
 * Allocate a buffer with correct size but BAD header (not 0xFF 0xD8).
 * Caller must free().
 */
static inline uint8_t* jpeg_alloc_bad_header(size_t size) {
    uint8_t* buf = jpeg_alloc_valid(size);
    if (!buf) return NULL;
    buf[0] = 0x00; buf[1] = 0x00;  // overwrite with invalid header
    return buf;
}

/**
 * Allocate a buffer with correct size but BAD footer (not 0xFF 0xD9).
 * Caller must free().
 */
static inline uint8_t* jpeg_alloc_bad_footer(size_t size) {
    uint8_t* buf = jpeg_alloc_valid(size);
    if (!buf) return NULL;
    buf[size-2] = 0x00; buf[size-1] = 0x00;  // overwrite with invalid footer
    return buf;
}

/**
 * Build a fully populated capture_result_t with a valid synthetic JPEG.
 * buf is heap-allocated — caller must free capture->buf when done.
 */
static inline capture_result_t make_capture_valid(int64_t ts, const char* camera_id) {
    capture_result_t c;
    memset(&c, 0, sizeof(c));
    c.buf         = jpeg_alloc_valid(JPEG_SIZE_VALID);
    c.len         = JPEG_SIZE_VALID;
    c.captured_at = ts;
    c.door        = 1;
    strncpy(c.camera_id,  camera_id ? camera_id : "cam-test", 31);
    return c;
}

/**
 * Build a capture_result_t simulating a corrupt (too-small) frame.
 */
static inline capture_result_t make_capture_corrupt_size(int64_t ts) {
    capture_result_t c;
    memset(&c, 0, sizeof(c));
    c.buf         = jpeg_alloc_valid(JPEG_SIZE_CORRUPT_SMALL);
    c.len         = JPEG_SIZE_CORRUPT_SMALL;  // below threshold
    c.captured_at = ts;
    c.door        = 1;
    strncpy(c.camera_id, "cam-test", 31);
    return c;
}

/**
 * Build a capture_result_t simulating a corrupt header.
 */
static inline capture_result_t make_capture_corrupt_header(int64_t ts) {
    capture_result_t c;
    memset(&c, 0, sizeof(c));
    c.buf         = jpeg_alloc_bad_header(JPEG_SIZE_VALID);
    c.len         = JPEG_SIZE_VALID;
    c.captured_at = ts;
    c.door        = 1;
    strncpy(c.camera_id, "cam-test", 31);
    return c;
}
