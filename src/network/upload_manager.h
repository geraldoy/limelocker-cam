#pragma once
#include <Arduino.h>

// Upload states
typedef enum {
    UPLOAD_IDLE = 0,
    UPLOAD_IN_PROGRESS,
    UPLOAD_BACKOFF
} upload_state_t;

// Initialize: scan /capture/ for pending tagged files
void upload_manager_init();

// Process one upload per call, check backoff, yield
// Call from Core 1 loop()
void upload_manager_loop();

// Queue a file for upload (called by booking_matcher on rename)
void upload_manager_queue_file(const char* filepath);

// Pending count for heartbeat reporting
uint32_t upload_manager_get_pending_count();

// Untagged upload count today for heartbeat reporting
uint32_t upload_manager_get_untagged_today();
