#pragma once
#include <Arduino.h>
#include "../types.h"

// Booking event from MQTT door_event
typedef struct {
    // 40 e nao 32: o sale_id do vending (Story 5.2) e um UUID de 36 chars +
    // NUL. Com 32 o strncpy truncava silenciosamente e a foto ficava tagueada
    // com um id que nao casa com venda nenhuma no backend.
    char booking_id[40];
    uint8_t door;
    int64_t start_ts;      // Epoch seconds
    int64_t end_ts;         // Epoch seconds
    char locker_id[32];
    int64_t received_at;    // When we received the event
    bool matched;           // Already matched to a photo
} booking_event_t;

// Initialize booking matcher
void booking_matcher_init();

// Main loop: process capture results, expire stale bookings
// Call from Core 1 loop()
void booking_matcher_loop();

// Direction A: Booking arrives via MQTT — scan SD for matching photo
void booking_matcher_on_booking(const booking_event_t* event);

// Direction B: Capture result arrives from Core 0 — search ring buffer
void booking_matcher_on_capture(const capture_result_t* result);
