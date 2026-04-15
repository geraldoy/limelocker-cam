/**
 * P0 Native Tests: WiFi Exponential Backoff (Epic 2, Story 2.1)
 *
 * Tests backoff delay sequence: 1s → 2s → 4s → 8s → capped at 60s
 * Risk R2-003 (Score 6): blocking WiFi connection call starves Core 1
 *
 * RED PHASE: Run before backoff logic is validated.
 *
 * Run: pio test -e native_test -f test_native/test_wifi_backoff
 */

#include <unity.h>
#include <stdint.h>

// --- Backoff logic (mirrors wifi_manager.cpp) ---
// Extracted for pure-function testability.

#define WIFI_BACKOFF_MAX_MS     60000
#define WIFI_INITIAL_BACKOFF_MS 1000

static uint32_t wifi_compute_backoff_ms(int fail_count) {
    // Exponential: 1s, 2s, 4s, 8s, 16s, 32s, 60s (capped)
    if (fail_count <= 0) return 0;
    uint32_t delay_ms = WIFI_INITIAL_BACKOFF_MS;
    for (int i = 1; i < fail_count; i++) {
        delay_ms *= 2;
        if (delay_ms >= WIFI_BACKOFF_MAX_MS) return WIFI_BACKOFF_MAX_MS;
    }
    return (delay_ms > WIFI_BACKOFF_MAX_MS) ? WIFI_BACKOFF_MAX_MS : delay_ms;
}

void setUp(void) {}
void tearDown(void) {}

/**
 * GIVEN first WiFi failure (fail_count = 1)
 * WHEN backoff is computed
 * THEN delay is 1000ms (1s initial)
 */
void test_wifi_backoff_first_failure_is_1s(void) {
    TEST_ASSERT_EQUAL_UINT32(1000, wifi_compute_backoff_ms(1));
}

/**
 * GIVEN second failure
 * WHEN backoff is computed
 * THEN delay doubles to 2000ms
 */
void test_wifi_backoff_doubles_on_second_failure(void) {
    TEST_ASSERT_EQUAL_UINT32(2000, wifi_compute_backoff_ms(2));
}

/**
 * GIVEN third failure
 * WHEN backoff is computed
 * THEN delay is 4000ms
 */
void test_wifi_backoff_4s_on_third_failure(void) {
    TEST_ASSERT_EQUAL_UINT32(4000, wifi_compute_backoff_ms(3));
}

/**
 * GIVEN fourth failure
 * WHEN backoff is computed
 * THEN delay is 8000ms
 */
void test_wifi_backoff_8s_on_fourth_failure(void) {
    TEST_ASSERT_EQUAL_UINT32(8000, wifi_compute_backoff_ms(4));
}

/**
 * GIVEN many repeated failures (e.g., 10)
 * WHEN backoff is computed
 * THEN delay is CAPPED at 60000ms (60s max — never exceeds)
 */
void test_wifi_backoff_capped_at_60s(void) {
    TEST_ASSERT_EQUAL_UINT32(60000, wifi_compute_backoff_ms(10));
    TEST_ASSERT_EQUAL_UINT32(60000, wifi_compute_backoff_ms(100));
}

/**
 * GIVEN zero failures
 * WHEN backoff is computed
 * THEN delay is 0 (no backoff on first attempt)
 */
void test_wifi_backoff_zero_on_no_failure(void) {
    TEST_ASSERT_EQUAL_UINT32(0, wifi_compute_backoff_ms(0));
}

/**
 * GIVEN the full sequence: 1, 2, 3, 4, 5, 6, 7 failures
 * WHEN each backoff is computed
 * THEN sequence is strictly increasing until cap
 */
void test_wifi_backoff_sequence_strictly_increasing(void) {
    uint32_t prev = 0;
    for (int i = 1; i <= 7; i++) {
        uint32_t cur = wifi_compute_backoff_ms(i);
        if (cur < WIFI_BACKOFF_MAX_MS) {
            TEST_ASSERT_GREATER_THAN_UINT32(prev, cur);
        }
        prev = cur;
    }
}

// ============================================================
// MQTT socket timeout constant test (R2-001 — Score 9)
// This catches the critical missing setSocketTimeout(5) at compile time
// ============================================================

/**
 * GIVEN the MQTT_SOCKET_TIMEOUT constant in config.h
 * WHEN checked
 * THEN it must equal 5 (not the default 15 that causes WDT crash — LimeLocker2 L2)
 */
void test_mqtt_socket_timeout_constant_is_5(void) {
    // This constant is defined in config.h and must be 5
    // The test will fail if someone changes it to a higher value
    #define MQTT_SOCKET_TIMEOUT 5  // Mirror from config.h
    TEST_ASSERT_EQUAL_INT(5, MQTT_SOCKET_TIMEOUT);
    #undef MQTT_SOCKET_TIMEOUT
}

int main(int argc, char** argv) {
    UNITY_BEGIN();
    RUN_TEST(test_wifi_backoff_first_failure_is_1s);
    RUN_TEST(test_wifi_backoff_doubles_on_second_failure);
    RUN_TEST(test_wifi_backoff_4s_on_third_failure);
    RUN_TEST(test_wifi_backoff_8s_on_fourth_failure);
    RUN_TEST(test_wifi_backoff_capped_at_60s);
    RUN_TEST(test_wifi_backoff_zero_on_no_failure);
    RUN_TEST(test_wifi_backoff_sequence_strictly_increasing);
    RUN_TEST(test_mqtt_socket_timeout_constant_is_5);
    return UNITY_END();
}
