#include "led_status.h"
#include "../config.h"
#include <Arduino.h>

static bool s_initialized = false;
static led_state_t s_current_state = LED_BOOTING;
static unsigned long s_last_blink = 0;
static bool s_blink_state = false;

void led_status_init() {
    if (s_initialized) return;

#if HAS_STATUS_LED
    pinMode(PIN_STATUS_LED, OUTPUT);
    digitalWrite(PIN_STATUS_LED, HIGH);  // OFF (active LOW)
    log_i("Status LED initialized on GPIO %d (active LOW)", PIN_STATUS_LED);
#else
    log_i("No status LED on this board — status indication via TFT only");
#endif

    s_current_state = LED_BOOTING;
    s_initialized = true;
}

void led_status_set(led_state_t state) {
    if (s_current_state == state) return;  // No change

    const char* state_names[] = {"BOOTING", "OK", "ERROR"};
    log_i("LED state: %s -> %s", state_names[s_current_state], state_names[state]);
    s_current_state = state;

#if HAS_STATUS_LED
    switch (state) {
        case LED_BOOTING:
            // Blinking handled in led_status_update()
            break;
        case LED_OK:
            digitalWrite(PIN_STATUS_LED, HIGH);  // OFF (healthy)
            log_i("LED: GPIO %d = HIGH (OFF)", PIN_STATUS_LED);
            break;
        case LED_ERROR:
            digitalWrite(PIN_STATUS_LED, LOW);   // ON (error)
            log_i("LED: GPIO %d = LOW (ON)", PIN_STATUS_LED);
            break;
    }
#endif
}

void led_status_update() {
#if HAS_STATUS_LED
    if (s_current_state == LED_BOOTING) {
        unsigned long now = millis();
        if (now - s_last_blink >= 500) {  // 500ms blink
            s_last_blink = now;
            s_blink_state = !s_blink_state;
            digitalWrite(PIN_STATUS_LED, s_blink_state ? LOW : HIGH);  // Toggle
        }
    }
#endif
}
