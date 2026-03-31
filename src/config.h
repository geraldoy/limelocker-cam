#pragma once

// ============================================================
// LimeLocker-Cam Configuration
// Multi-board support: each board has its own pin/feature header
// Select board via build_flags: -DCAMERA_MODEL_AI_THINKER or -DCAMERA_MODEL_TCAMERA_PLUS
// ============================================================

// Board-specific pin definitions and features
#if defined(CAMERA_MODEL_AI_THINKER)
  #include "boards/board_ai_thinker.h"
#elif defined(CAMERA_MODEL_TCAMERA_PLUS)
  #include "boards/board_tcamera_plus.h"
// Future boards:
// #elif defined(CAMERA_MODEL_TCAMERA_S3)
//   #include "boards/board_tcamera_s3.h"
// #elif defined(CAMERA_MODEL_ESP32S3_EYE)
//   #include "boards/board_esp32s3_eye.h"
#else
  #error "No camera model defined! Add -DCAMERA_MODEL_xxx to build_flags"
#endif

// ============================================================
// Common constants (shared across all boards)
// ============================================================

// Timing
#define HEARTBEAT_INTERVAL_MS       30000
#define NTP_SYNC_INTERVAL_MS        3600000   // 1 hour (E7 override of PRD 6h)
#define WIFI_CONNECT_TIMEOUT_MS     15000
#define WIFI_BACKOFF_MAX_MS         60000
#define BOOT_DELAY_MAX_MS           10000     // Random 1-10s
#define MQTT_SOCKET_TIMEOUT         5         // L2: CRITICAL — prevents WDT crash
#define WDT_TIMEOUT_S               15

// Evidence capture
#define MAX_RETRIES                 3
#define UXGA_MIN_SIZE               15000     // 15KB min valid JPEG
#define LED_WARMUP_MS               150
#define LED_SD_SETTLE_MS            10

// Motion detection
#define MOTION_THRESHOLD_PCT        15      // % of blocks that must change to trigger
#define MOTION_PER_PIXEL_THRESH     25      // per-pixel difference threshold (0-255)
#define MOTION_DEBOUNCE_MS          5000    // 5-second debounce between events
#define MOTION_FPS                  5       // frames per second for monitoring
#define MOTION_FRAME_INTERVAL_MS    200     // 1000 / MOTION_FPS

// SD card management
#define SD_CLEANUP_THRESHOLD_PCT    80
#define UNTAGGED_DAILY_CAP          100

// Booking matcher
#define BOOKING_TIME_TOLERANCE_S    30
#define BOOKING_RING_SIZE           100
#define BOOKING_SCAN_MAX_FILES      1000

// NVS configuration
#define NVS_NAMESPACE              "limecam"
#define NVS_FLUSH_THRESHOLD        100     // Write counters every 100 boots
#define NVS_MAX_STRING_LEN         65      // Max for WiFi password (64 + null)
#define NVS_BOOT_RATE_LIMIT        3600    // 1 hour in seconds — firmware bug threshold
#define NVS_AUTO_FORMAT_SD         false   // Set to true via MQTT to format SD on next boot

// Upload
#define UPLOAD_HEAP_MIN             80000
#define UPLOAD_BACKOFF_INITIAL_MS   10000    // 10s initial retry
#define UPLOAD_BACKOFF_MAX_MS       300000   // 5 min max retry
#define UPLOAD_HTTP_TIMEOUT_MS      10000    // 10s HTTP timeout
#define UPLOAD_UNTAGGED_DAILY_MAX   100

// Supabase Storage (configure per deployment)
#define SUPABASE_URL                "https://YOUR-PROJECT.supabase.co"
#define SUPABASE_ANON_KEY           "YOUR-ANON-KEY"
#define SUPABASE_STORAGE_BUCKET     "evidence"

// Firmware
#define FIRMWARE_VERSION            "1.0.0"
