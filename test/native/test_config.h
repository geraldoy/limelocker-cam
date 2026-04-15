/**
 * test/native/test_config.h — Shared test constants for all native test suites
 *
 * Include this header in any native test file that needs canonical values for
 * thresholds, timestamps, or host names. Keeping them here avoids literal
 * duplication across six suites, and means a single change propagates everywhere.
 *
 * Usage:
 *   #include "../test_config.h"   // from test/native/test_*/
 *   #include "test_config.h"      // if CFLAGS include -I test/native
 */

#pragma once

#include <stdint.h>

// ─────────────────────────────────────────────────────────────────────────────
// Timestamp anchor
// 2026-04-15 12:00:00 UTC — used as BASE_TS across booking and time-window tests
// ─────────────────────────────────────────────────────────────────────────────
static const int64_t TEST_BASE_TS = 1776247200LL;

// ─────────────────────────────────────────────────────────────────────────────
// Booking matcher constants (must mirror config.h values)
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_BOOKING_RING_SIZE         100
#define TEST_BOOKING_TIME_TOLERANCE_S  30     // ±30s primary window
#define TEST_BOOKING_TIME_WIDEN_S      60     // ±60s widened window

// ─────────────────────────────────────────────────────────────────────────────
// JPEG validation thresholds (must mirror camera_driver.cpp)
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_JPEG_MIN_SIZE_BYTES       15000  // below this = corrupt
#define TEST_JPEG_MAX_CONSECUTIVE_FAIL 3      // after 3 failures, fallback SVGA

// JPEG magic bytes
#define TEST_JPEG_SOI_0  0xFF
#define TEST_JPEG_SOI_1  0xD8
#define TEST_JPEG_EOI_0  0xFF
#define TEST_JPEG_EOI_1  0xD9

// ─────────────────────────────────────────────────────────────────────────────
// WiFi / MQTT timeouts (must mirror config.h and wifi_manager.cpp)
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_WIFI_BACKOFF_INITIAL_S    1
#define TEST_WIFI_BACKOFF_MAX_S        60
#define TEST_MQTT_SOCKET_TIMEOUT_S     5      // R2-001 gate: must stay ≤5

// ─────────────────────────────────────────────────────────────────────────────
// OTA security (must mirror ota_manager.cpp allow-list)
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_OTA_VALID_HOST     "ucnofbrxoeuvnxajpfan.supabase.co"
#define TEST_OTA_VALID_BUCKET   "firmware"
#define TEST_OTA_VALID_URL      "https://ucnofbrxoeuvnxajpfan.supabase.co/storage/v1/object/public/firmware/esp32cam-latest.bin"

// ─────────────────────────────────────────────────────────────────────────────
// Heartbeat JSON contract
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_HEARTBEAT_FIELD_COUNT     16
#define TEST_HEARTBEAT_DEVICE_ID       "cam-door-01"
#define TEST_HEARTBEAT_FIRMWARE_VER    "1.0.0"

// ─────────────────────────────────────────────────────────────────────────────
// Filename generation
// ─────────────────────────────────────────────────────────────────────────────
#define TEST_FILENAME_CAMERA_ID        "cam-door-01"
#define TEST_FILENAME_BOOKING_ID       "BKG-001"
