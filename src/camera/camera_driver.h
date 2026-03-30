#pragma once
#include <Arduino.h>
#include "esp_camera.h"
#include "../types.h"

// Initialize OV2640 camera in UXGA mode with PSRAM frame buffers
// MUST be called before WiFi init (E4: PSRAM contiguous allocation)
bool camera_driver_init();

// Capture evidence photo with LED flash sequence (E6 compliance)
// Returns frame buffer pointer in PSRAM — caller must return with esp_camera_fb_return()
// Returns NULL on failure after MAX_RETRIES attempts
camera_fb_t* camera_capture_evidence();

// Validate JPEG integrity (E1: 5-8% UXGA corruption)
bool validate_jpeg(const uint8_t* buf, size_t len);

// Get UXGA failure count for heartbeat reporting
uint32_t camera_get_uxga_fail_count();

// Camera task for Core 0 — checks capture request queue, captures, pushes results
void camera_task(void* param);
