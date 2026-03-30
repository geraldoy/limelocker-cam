#pragma once
#include <Arduino.h>

// LED state enumeration
typedef enum {
    LED_BOOTING,    // Blinking red (booting/initializing)
    LED_OK,         // LED OFF (healthy, no error)
    LED_ERROR       // Solid red (error condition)
} led_state_t;

// Initialize status LED GPIO
void led_status_init();

// Set LED state (triggers pattern update)
void led_status_set(led_state_t state);

// Update LED blink pattern (call in loop for non-blocking blink)
void led_status_update();
