#pragma once
#include <Arduino.h>

// Initialize motion detection: allocate QVGA grayscale frame buffers in PSRAM
// MUST be called during camera init phase (E4: before WiFi)
// Returns false if PSRAM allocation fails (motion detection disabled)
bool motion_detect_init();

// Compare current QVGA grayscale frame against previous frame
// Returns true if motion detected (changed blocks > MOTION_THRESHOLD_PCT)
// Stores current frame as reference for next comparison
bool motion_detect_check(const uint8_t* frame, size_t len);

// Debounce-aware motion trigger check
// Returns true if motion detected AND debounce period (5s) has expired
// Updates last motion time on trigger
bool motion_detect_is_triggered();

// Check if motion detection is available (PSRAM allocation succeeded)
bool motion_detect_is_enabled();
