#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

typedef struct {
    // 40 chars: o sale_id do vending (Story 5.2) e um UUID (36) + NUL. Com 32
    // o id era truncado em silencio ao atravessar a fila entre cores, e a foto
    // chegava ao SD com um tag que nao casa com venda nenhuma.
    char booking_id[40];
    uint8_t door;
    int64_t timestamp;
} capture_request_t;

typedef struct {
    char filename[64];
    char booking_id[40];
    int64_t timestamp;
    uint32_t file_size;
    bool valid;             // JPEG validation passed
} capture_result_t;

// Inter-core queues (ADR-002)
extern QueueHandle_t g_capture_request_queue;  // Core 1 -> Core 0
extern QueueHandle_t g_capture_result_queue;   // Core 0 -> Core 1
