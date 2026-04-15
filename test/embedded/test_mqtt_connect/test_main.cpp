/**
 * Embedded Integration Test: MQTT Connect + Receive Door Event (Epic 3)
 *
 * Requires:
 *   1. Physical ESP32-CAM on the same WiFi network as your dev machine
 *   2. MQTT broker accessible from the ESP32 (local Mosquitto or EMQX)
 *   3. test/embedded/test_secrets.h with credentials
 *      (copy from test_secrets.h.example and fill in)
 *
 * Run: pio test -e esp32cam_test -f embedded/test_mqtt_connect
 *
 * What this tests:
 *   T1: WiFi connects within WIFI_CONNECT_TIMEOUT_MS (15s)
 *   T2: PubSubClient connects to the configured MQTT broker
 *   T3: Heartbeat JSON can be published without error
 *   T4: A door_event published to the broker arrives back in the callback
 *       (roundtrip via broker — tests subscribe + receive path)
 *   T5: MQTT_SOCKET_TIMEOUT constant is exactly 5s (R2-001 regression gate)
 *
 * Risks covered:
 *   R2-001 (Score 9): MQTT socket timeout WDT crash
 *   R3-001 (Score 6): Booking matcher receives correct data from MQTT message
 *
 * Setup (one-time):
 *   # Install local broker (macOS)
 *   brew install mosquitto
 *   mosquitto -v   # runs on 127.0.0.1:1883
 *
 *   # On same machine, publish a test door_event after device connects:
 *   mosquitto_pub -t "limelocker/1/door_event" \
 *     -m '{"booking_id":"BKG-TEST","door":1,"start_ts":1776247200,"end_ts":1776247260,"locker_id":"test"}'
 */

// PubSubClient defines MQTT_SOCKET_TIMEOUT 15 — undef before config.h redefines it to 5
// so the compiler doesn't warn about redefinition. We check the value in T5.
#include <PubSubClient.h>
#undef MQTT_SOCKET_TIMEOUT

#include <unity.h>
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>

// Must come after the undef above so config.h's value (5) wins
#include "../../src/config.h"

// Test credentials — not committed to git
#include "../test_secrets.h"
// Provides:
//   TEST_WIFI_SSID, TEST_WIFI_PASS
//   TEST_MQTT_HOST, TEST_MQTT_PORT, TEST_MQTT_USER, TEST_MQTT_PASS
//   TEST_CAMERA_ID, TEST_LOCKER_ID

// R2-001 regression gate: MQTT_SOCKET_TIMEOUT in config.h must stay at 5.
// PubSubClient's default is 15 — that value causes WDT crashes at 93s uptime.
#define EXPECTED_MQTT_SOCKET_TIMEOUT_S  5

// Timeouts
#define WIFI_CONNECT_TIMEOUT_MS   15000
#define MQTT_CONNECT_TIMEOUT_MS    5000

// Topics
static char s_topic_heartbeat[64];
static char s_topic_cmd[64];

// Callback tracking
static bool    s_door_event_received  = false;
static char    s_received_booking_id[32] = {0};
static int64_t s_received_start_ts   = 0;

// ── MQTT objects ─────────────────────────────────────────────────────────────
static WiFiClient    s_wifi_client;
static PubSubClient  s_mqtt(s_wifi_client);

// ── Message callback ─────────────────────────────────────────────────────────
static void on_message(char* topic, byte* payload, unsigned int length) {
    char buf[256];
    size_t copy_len = (length < sizeof(buf) - 1) ? length : sizeof(buf) - 1;
    memcpy(buf, payload, copy_len);
    buf[copy_len] = '\0';

    Serial.printf("[MQTT rx] topic=%s payload=%s\n", topic, buf);

    if (strstr(topic, "/door_event")) {
        JsonDocument doc;
        if (deserializeJson(doc, buf) == DeserializationError::Ok) {
            const char* bid = doc["booking_id"] | "";
            strncpy(s_received_booking_id, bid, sizeof(s_received_booking_id) - 1);
            s_received_start_ts = doc["start_ts"] | (int64_t)0;
            s_door_event_received = true;
        }
    }
}

// ── setUp / tearDown ──────────────────────────────────────────────────────────
void setUp(void) {
    s_door_event_received = false;
    memset(s_received_booking_id, 0, sizeof(s_received_booking_id));
    s_received_start_ts = 0;
}

void tearDown(void) {}

// ────────────────────────────────────────────────────────────────────────────
// Test 1: WiFi connects within 15s
// ────────────────────────────────────────────────────────────────────────────
void test_wifi_connects_within_timeout(void) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(TEST_WIFI_SSID, TEST_WIFI_PASS);

    Serial.printf("[WiFi] Connecting to %s...\n", TEST_WIFI_SSID);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - start > WIFI_CONNECT_TIMEOUT_MS) {
            break;
        }
        delay(250);
        Serial.print(".");
    }
    Serial.println();

    TEST_ASSERT_EQUAL_MESSAGE(WL_CONNECTED, (int)WiFi.status(),
        "WiFi did not connect within 15s — check SSID/password in test_secrets.h");

    Serial.printf("[WiFi] Connected: %s\n", WiFi.localIP().toString().c_str());
}

// ────────────────────────────────────────────────────────────────────────────
// Test 2: PubSubClient connects to MQTT broker
// ────────────────────────────────────────────────────────────────────────────
void test_mqtt_client_connects(void) {
    TEST_ASSERT_EQUAL_MESSAGE(WL_CONNECTED, (int)WiFi.status(),
        "WiFi not connected — test_wifi_connects_within_timeout must pass first");

    // Build topic strings
    snprintf(s_topic_heartbeat, sizeof(s_topic_heartbeat),
             "limecam/%s/heartbeat", TEST_CAMERA_ID);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd),
             "limecam/%s/command", TEST_CAMERA_ID);

    // Configure client — CRITICAL: socket timeout must be 5s (R2-001)
    s_mqtt.setServer(TEST_MQTT_HOST, TEST_MQTT_PORT);
    s_mqtt.setSocketTimeout(EXPECTED_MQTT_SOCKET_TIMEOUT_S);
    s_mqtt.setBufferSize(512);
    s_mqtt.setCallback(on_message);

    // Connect
    bool connected;
    if (strlen(TEST_MQTT_USER) > 0) {
        connected = s_mqtt.connect(TEST_CAMERA_ID, TEST_MQTT_USER, TEST_MQTT_PASS);
    } else {
        connected = s_mqtt.connect(TEST_CAMERA_ID);
    }

    if (!connected) {
        Serial.printf("[MQTT] connect failed, rc=%d\n", s_mqtt.state());
        Serial.printf("[MQTT] broker=%s:%d\n", TEST_MQTT_HOST, TEST_MQTT_PORT);
    }

    TEST_ASSERT_TRUE_MESSAGE(connected,
        "MQTT connect failed — check TEST_MQTT_HOST/PORT/USER/PASS in test_secrets.h "
        "and confirm broker is running (mosquitto -v or EMQX dashboard)");

    // Subscribe to door events and commands
    s_mqtt.subscribe("limelocker/+/door_event", 0);
    s_mqtt.subscribe(s_topic_cmd, 1);

    Serial.printf("[MQTT] Connected to %s:%d\n", TEST_MQTT_HOST, TEST_MQTT_PORT);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 3: Publish heartbeat JSON — no error returned
// ────────────────────────────────────────────────────────────────────────────
void test_mqtt_publish_heartbeat_json(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mqtt.connected(),
        "MQTT not connected — test_mqtt_client_connects must pass first");

    // Build minimal heartbeat payload (mirrors heartbeat.cpp structure)
    JsonDocument doc;
    doc["camera_id"]       = TEST_CAMERA_ID;
    doc["locker_id"]       = TEST_LOCKER_ID;
    doc["status"]          = "ok";
    doc["firmware_version"] = "1.0.0";
    doc["heap_free"]       = (int)ESP.getFreeHeap();
    doc["uptime_s"]        = (int)(millis() / 1000);
    doc["ntp_synced"]      = false;

    char buf[256];
    size_t len = serializeJson(doc, buf, sizeof(buf));
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, (int)len, "Heartbeat JSON serialization failed");

    bool ok = s_mqtt.publish(s_topic_heartbeat, buf, /*retained=*/false);

    // Give broker a moment to process
    s_mqtt.loop();
    delay(100);
    s_mqtt.loop();

    TEST_ASSERT_TRUE_MESSAGE(ok,
        "mqtt.publish() heartbeat returned false — may be disconnected or buffer too small");

    Serial.printf("[MQTT] Heartbeat published to %s: %s\n", s_topic_heartbeat, buf);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 4: Publish a door_event to the broker, receive it back in callback
//
// The device subscribes to "limelocker/+/door_event" and then publishes one
// itself. The broker echoes it back (because the device is both publisher and
// subscriber). This proves the full subscribe → broker → callback path works.
//
// Expected: callback fires, booking_id "BKG-ROUNDTRIP" is parsed correctly.
// ────────────────────────────────────────────────────────────────────────────
void test_mqtt_receives_door_event_roundtrip(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mqtt.connected(),
        "MQTT not connected — test_mqtt_client_connects must pass first");

    // Publish a test booking event to the door_event topic
    const char* door_event_topic = "limelocker/1/door_event";
    const char* door_event_payload =
        "{\"booking_id\":\"BKG-ROUNDTRIP\","
        "\"door\":1,"
        "\"start_ts\":1776247200,"
        "\"end_ts\":1776247260,"
        "\"locker_id\":\"locker-test\"}";

    bool pub_ok = s_mqtt.publish(door_event_topic, door_event_payload);
    TEST_ASSERT_TRUE_MESSAGE(pub_ok,
        "Failed to publish test door_event — MQTT may have disconnected");

    Serial.printf("[MQTT] Published door_event: %s\n", door_event_payload);

    // Wait up to 2s for the broker to echo it back via our subscription
    unsigned long wait_start = millis();
    while (!s_door_event_received && (millis() - wait_start < 2000)) {
        s_mqtt.loop();
        delay(50);
    }

    TEST_ASSERT_TRUE_MESSAGE(s_door_event_received,
        "door_event not received within 2s — subscription may not be active or broker is not echoing");

    // Verify the parsed booking_id matches what we sent
    TEST_ASSERT_EQUAL_STRING_MESSAGE("BKG-ROUNDTRIP", s_received_booking_id,
        "Parsed booking_id does not match published value — JSON parsing broken");

    // Verify start_ts was parsed as a number (not 0)
    TEST_ASSERT_EQUAL_INT64_MESSAGE(1776247200LL, s_received_start_ts,
        "start_ts not parsed correctly from door_event JSON");

    Serial.printf("[MQTT] Roundtrip OK: booking_id=%s start_ts=%lld\n",
                  s_received_booking_id, (long long)s_received_start_ts);
}

// ────────────────────────────────────────────────────────────────────────────
// Test 5: MQTT_SOCKET_TIMEOUT compile-time regression gate
//
// R2-001 (Score 9): if MQTT_SOCKET_TIMEOUT > 5, the MQTT loop blocks for up
// to TIMEOUT seconds before returning control to the FreeRTOS WDT feed.
// With the default PubSubClient timeout of 15s this caused WDT resets at 93s
// uptime in production.
//
// This test DOES NOT connect — it simply checks the constant value at compile
// time and runtime. If someone accidentally bumps the value in config.h, this
// test fails before the PR can merge.
// ────────────────────────────────────────────────────────────────────────────
void test_mqtt_socket_timeout_is_5s(void) {
    // MQTT_SOCKET_TIMEOUT is defined in config.h (included at top of file).
    // PubSubClient's own default is 15; we undef it before including config.h
    // so the value here is always the production value from our codebase.
    int actual = MQTT_SOCKET_TIMEOUT;

    // Gate: must be exactly 5. Any larger value risks WDT crash.
    // Any smaller value risks premature disconnect on slow brokers.
    TEST_ASSERT_EQUAL_MESSAGE(EXPECTED_MQTT_SOCKET_TIMEOUT_S, actual,
        "MQTT_SOCKET_TIMEOUT in config.h is not 5s — R2-001 regression: "
        "value > 5 causes WDT crash; fix before merging");
}

// ────────────────────────────────────────────────────────────────────────────
// Entry point
// ────────────────────────────────────────────────────────────────────────────
void setup(void) {
    Serial.begin(115200);
    delay(500);

    UNITY_BEGIN();
    RUN_TEST(test_wifi_connects_within_timeout);
    RUN_TEST(test_mqtt_client_connects);
    RUN_TEST(test_mqtt_publish_heartbeat_json);
    RUN_TEST(test_mqtt_receives_door_event_roundtrip);
    RUN_TEST(test_mqtt_socket_timeout_is_5s);
    UNITY_END();

    // Disconnect cleanly
    if (s_mqtt.connected()) s_mqtt.disconnect();
    WiFi.disconnect();
}

void loop(void) {}
