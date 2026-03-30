#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

typedef struct {
    char booking_id[32];
    uint8_t door;
    int64_t timestamp;
} capture_request_t;

typedef struct {
    char filename[64];
    char booking_id[32];
    int64_t timestamp;
    uint32_t file_size;
    bool valid;             // JPEG validation passed
} capture_result_t;

// Inter-core queues (ADR-002)
extern QueueHandle_t g_capture_request_queue;  // Core 1 -> Core 0
extern QueueHandle_t g_capture_result_queue;   // Core 0 -> Core 1
