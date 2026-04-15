/**
 * test/native/mocks/esp_camera_mock.h — ESP32 camera API mock for host-compiled tests
 *
 * Provides stub types and functions that mirror esp_camera.h so that camera-
 * related source files can be compiled and tested on macOS/Linux without the
 * ESP32 IDF toolchain.
 *
 * HOW TO USE:
 *   1. Add  -I test/native/mocks  to build_flags in [env:native_test]
 *   2. Include this file BEFORE any source that includes <esp_camera.h>:
 *
 *        #define ESP_CAMERA_MOCK
 *        #include "esp_camera_mock.h"
 *        // ... source under test ...
 *
 *   3. For tests that need to simulate capture results, set the globals
 *      g_mock_frame_buf and g_mock_frame_len before calling the function
 *      under test, then inspect g_mock_fb_returned_count after.
 *
 * WHAT THIS MOCK DOES NOT EMULATE:
 *   - PSRAM allocation (returns heap memory instead)
 *   - DMA-backed frame buffers
 *   - Hardware-specific error codes beyond ESP_OK / ESP_FAIL
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifndef ESP_OK
#  define ESP_OK   0
#  define ESP_FAIL -1
typedef int esp_err_t;
#endif

// ─────────────────────────────────────────────────────────────────────────────
// esp_camera.h type mirrors
// ─────────────────────────────────────────────────────────────────────────────

typedef enum {
    PIXFORMAT_JPEG = 4,
    PIXFORMAT_RGB565,
    PIXFORMAT_YUV422,
    PIXFORMAT_GRAYSCALE,
} pixformat_t;

typedef enum {
    FRAMESIZE_QQVGA = 0,  // 160x120
    FRAMESIZE_QVGA,       // 320x240
    FRAMESIZE_CIF,        // 400x296
    FRAMESIZE_VGA,        // 640x480
    FRAMESIZE_SVGA,       // 800x600
    FRAMESIZE_XGA,        // 1024x768
    FRAMESIZE_SXGA,       // 1280x1024
    FRAMESIZE_UXGA,       // 1600x1200
} framesize_t;

typedef struct {
    int pin_pwdn;
    int pin_reset;
    int pin_xclk;
    int pin_sccb_sda;
    int pin_sccb_scl;
    int pin_d7, pin_d6, pin_d5, pin_d4, pin_d3, pin_d2, pin_d1, pin_d0;
    int pin_vsync;
    int pin_href;
    int pin_pclk;
    int xclk_freq_hz;
    int ledc_timer;
    int ledc_channel;
    pixformat_t pixel_format;
    framesize_t frame_size;
    int jpeg_quality;
    size_t fb_count;
    int fb_location;
    int grab_mode;
} camera_config_t;

typedef struct {
    uint8_t*    buf;
    size_t      len;
    size_t      width;
    size_t      height;
    pixformat_t format;
    uint64_t    timestamp;
} camera_fb_t;

// ─────────────────────────────────────────────────────────────────────────────
// Mock state — set these before calling functions under test
// ─────────────────────────────────────────────────────────────────────────────

// Pointer to raw bytes returned by esp_camera_fb_get().
// If NULL, mock allocates a synthetic JPEG of g_mock_frame_len bytes.
static uint8_t* g_mock_frame_buf       = NULL;
static size_t   g_mock_frame_len       = 32000;   // default: valid size (>15000)
static int      g_mock_init_result     = ESP_OK;
static int      g_mock_fb_get_count    = 0;
static int      g_mock_fb_returned_count = 0;

// When > 0, esp_camera_fb_get() returns NULL for the next N calls.
static int      g_mock_capture_fail_n  = 0;

// Synthetic JPEG: 0xFF 0xD8 ... (len-2 padding bytes) ... 0xFF 0xD9
static camera_fb_t* _mock_make_fb(void) {
    camera_fb_t* fb = (camera_fb_t*)malloc(sizeof(camera_fb_t));
    if (!fb) return NULL;
    memset(fb, 0, sizeof(*fb));

    if (g_mock_frame_buf) {
        fb->buf = g_mock_frame_buf;
        fb->len = g_mock_frame_len;
    } else {
        fb->buf = (uint8_t*)malloc(g_mock_frame_len);
        if (!fb->buf) { free(fb); return NULL; }
        memset(fb->buf, 0xAA, g_mock_frame_len);
        // Write JPEG header and footer
        if (g_mock_frame_len >= 2) {
            fb->buf[0] = 0xFF;
            fb->buf[1] = 0xD8;
        }
        if (g_mock_frame_len >= 2) {
            fb->buf[g_mock_frame_len - 2] = 0xFF;
            fb->buf[g_mock_frame_len - 1] = 0xD9;
        }
        fb->len = g_mock_frame_len;
    }
    fb->format = PIXFORMAT_JPEG;
    fb->width  = 1600;
    fb->height = 1200;
    return fb;
}

// ─────────────────────────────────────────────────────────────────────────────
// Mock API implementations
// ─────────────────────────────────────────────────────────────────────────────

static inline esp_err_t esp_camera_init(const camera_config_t* config) {
    (void)config;
    return (esp_err_t)g_mock_init_result;
}

static inline esp_err_t esp_camera_deinit(void) {
    return ESP_OK;
}

static inline camera_fb_t* esp_camera_fb_get(void) {
    if (g_mock_capture_fail_n > 0) {
        g_mock_capture_fail_n--;
        return NULL;
    }
    g_mock_fb_get_count++;
    return _mock_make_fb();
}

static inline void esp_camera_fb_return(camera_fb_t* fb) {
    if (!fb) return;
    // Only free the buf if we allocated it (not when caller provided g_mock_frame_buf)
    if (fb->buf && fb->buf != g_mock_frame_buf) {
        free(fb->buf);
    }
    free(fb);
    g_mock_fb_returned_count++;
}

// ─────────────────────────────────────────────────────────────────────────────
// Helper: reset all mock state between test cases
// ─────────────────────────────────────────────────────────────────────────────
static inline void esp_camera_mock_reset(void) {
    g_mock_frame_buf         = NULL;
    g_mock_frame_len         = 32000;
    g_mock_init_result       = ESP_OK;
    g_mock_fb_get_count      = 0;
    g_mock_fb_returned_count = 0;
    g_mock_capture_fail_n    = 0;
}
