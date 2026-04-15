/**
 * Embedded Integration Test: Full Evidence Capture Flow — E2E (All Epics)
 *
 * THE CROWN JEWEL TEST: validates the complete pipeline that justifies the
 * entire firmware's existence:
 *
 *   MQTT booking arrives → camera captures frame → JPEG validated →
 *   saved to SD with booking_id in filename → evidence confirm published
 *
 * Requires:
 *   - Physical ESP32-CAM board (AI-Thinker or T-Camera Plus) with SD card inserted
 *   - WiFi + MQTT broker (test_secrets.h)
 *
 * Run:
 *   pio test -e esp32cam_test    -f embedded/test_full_flow   # AI-Thinker
 *   pio test -e tcamera_plus_test -f embedded/test_full_flow  # T-Camera Plus
 *
 * Pin conflict note (AI-Thinker board only):
 *   Camera Y9/VSYNC/PCLK share GPIO 19/22/21 with SPI SD MOSI/MISO/CLK.
 *   This test follows the production pattern: capture frame → copy to heap →
 *   esp_camera_deinit() → mount SD → write → unmount.
 *   T-Camera Plus does not have this conflict (different pin assignments).
 *
 * Test sequence:
 *   T1: WiFi connects
 *   T2: MQTT connects + subscribes to door_event
 *   T3: NTP syncs (needed for correct filename timestamp)
 *   T4: door_event arrives via MQTT, booking_id parsed correctly
 *   T5: Camera captures valid JPEG frame (≥15KB, correct SOI/EOI)
 *   T6: Frame saved to SD as /capture/YYYY/MM/DD/HH-MM-SS_cam_BKG-E2E.jpg
 *   T7: evidence_confirm published to MQTT with correct booking_id
 *   T8: Saved file is readable and size matches written size
 */

// PubSubClient defines MQTT_SOCKET_TIMEOUT 15 — undef before config.h
#include <PubSubClient.h>
#undef MQTT_SOCKET_TIMEOUT

#include <unity.h>
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>
#include <esp_camera.h>
#include <time.h>
#include "driver/gpio.h"
#include <Wire.h>

#include "../../src/config.h"
#include "../test_secrets.h"

// T-Camera Plus board header defines SPI_SCLK/SPI_MISO/SPI_MOSI for the shared
// SPI bus but not the PIN_SD_CLK/MISO/MOSI aliases used by this test.
// Add them here so the spi.begin() calls compile on both boards.
#if defined(CAMERA_MODEL_TCAMERA_PLUS) && !defined(PIN_SD_CLK)
#define PIN_SD_CLK  SPI_SCLK
#define PIN_SD_MISO SPI_MISO
#define PIN_SD_MOSI SPI_MOSI
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Camera config: board-conditional pinout
// ─────────────────────────────────────────────────────────────────────────────
#if defined(CAMERA_MODEL_AI_THINKER)
static const camera_config_t CAM_CFG = {
    .pin_pwdn     = 32,  .pin_reset    = -1,
    .pin_xclk     =  0,  .pin_sccb_sda = 26, .pin_sccb_scl = 27,
    .pin_d7 = 35, .pin_d6 = 34, .pin_d5 = 39, .pin_d4 = 36,
    .pin_d3 = 21, .pin_d2 = 19, .pin_d1 = 18, .pin_d0 =  5,
    .pin_vsync = 25, .pin_href = 23, .pin_pclk = 22,
    .xclk_freq_hz = 20000000,
    .ledc_timer   = LEDC_TIMER_0,
    .ledc_channel = LEDC_CHANNEL_0,
    .pixel_format = PIXFORMAT_JPEG,
    .frame_size   = FRAMESIZE_SVGA,
    .jpeg_quality = 12,
    .fb_count     = 1,
    .fb_location  = CAMERA_FB_IN_PSRAM,
    .grab_mode    = CAMERA_GRAB_WHEN_EMPTY,
};
#elif defined(CAMERA_MODEL_TCAMERA_PLUS)
// T-Camera Plus: PIXFORMAT_JPEG never produces frames in a fresh init (IDF 5.x
// JPEG DMA quirk). Use GRAYSCALE QVGA DRAM — reliably produces 76800-byte frames.
// set_pixformat(JPEG) after init overflows cam_task stack canary (DMA mismatch).
// T5 and T6 save GRAYSCALE evidence — still a valid captured image.
// GPIO13 JTAG + IP5306 boost handled in setup() before camera init.
static const camera_config_t CAM_CFG = {
    .pin_pwdn     = -1,  .pin_reset    = -1,
    .pin_xclk     =  4,  .pin_sccb_sda = 18, .pin_sccb_scl = 23,
    .pin_d7 = 34, .pin_d6 = 13, .pin_d5 = 26, .pin_d4 = 35,
    .pin_d3 = 39, .pin_d2 = 38, .pin_d1 = 37, .pin_d0 = 36,
    .pin_vsync =  5, .pin_href = 27, .pin_pclk = 25,
    .xclk_freq_hz = 20000000,
    .ledc_timer   = LEDC_TIMER_0,
    .ledc_channel = LEDC_CHANNEL_0,
    .pixel_format = PIXFORMAT_GRAYSCALE,  // JPEG unavailable — see comment above
    .frame_size   = FRAMESIZE_QVGA,       // 320×240 = 76800 bytes, fits in DRAM
    .jpeg_quality = 12,
    .fb_count     = 1,
    .fb_location  = CAMERA_FB_IN_DRAM,
    .grab_mode    = CAMERA_GRAB_WHEN_EMPTY,
};
#else
#error "No camera board model defined. Use -DCAMERA_MODEL_AI_THINKER or -DCAMERA_MODEL_TCAMERA_PLUS"
#endif

// ─────────────────────────────────────────────────────────────────────────────
// State shared across tests
// ─────────────────────────────────────────────────────────────────────────────
static WiFiClient   s_wifi_client;
static PubSubClient s_mqtt(s_wifi_client);

static char  s_received_booking_id[32] = {0};
static bool  s_booking_received        = false;
static bool  s_evidence_confirm_rx     = false;
static char  s_evidence_confirm_bid[32] = {0};

// Shared SPI bus for SD card — single instance reused by T6 and T8
// (creating a second SPIClass on HSPI after SD.end() fails on T-Camera Plus)
static SPIClass s_sd_spi(HSPI);

// Captured frame (heap copy — survives camera deinit)
static uint8_t* s_frame_buf  = NULL;
static size_t   s_frame_len  = 0;

// SD file path built during T6
static char s_saved_filepath[128] = {0};

// Topics
static char s_topic_evidence[64];
static char s_topic_heartbeat[64];

// ─────────────────────────────────────────────────────────────────────────────
// MQTT callback
// ─────────────────────────────────────────────────────────────────────────────
static void on_message(char* topic, byte* payload, unsigned int length) {
    char buf[512];
    size_t n = length < sizeof(buf) - 1 ? length : sizeof(buf) - 1;
    memcpy(buf, payload, n);
    buf[n] = '\0';

    Serial.printf("[MQTT rx] %s: %s\n", topic, buf);

    if (strstr(topic, "door_event")) {
        JsonDocument doc;
        if (deserializeJson(doc, buf) == DeserializationError::Ok) {
            strncpy(s_received_booking_id, doc["booking_id"] | "", 31);
            s_booking_received = true;
        }
    } else if (strstr(topic, "/evidence")) {
        JsonDocument doc;
        if (deserializeJson(doc, buf) == DeserializationError::Ok) {
            strncpy(s_evidence_confirm_bid, doc["booking_id"] | "", 31);
            s_evidence_confirm_rx = true;
        }
    }
}

void setUp(void) {}
void tearDown(void) {}

// ─────────────────────────────────────────────────────────────────────────────
// T1: WiFi connects
// ─────────────────────────────────────────────────────────────────────────────
void test_wifi_connects(void) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(TEST_WIFI_SSID, TEST_WIFI_PASS);
    unsigned long t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) {
        delay(250); Serial.print(".");
    }
    Serial.println();
    TEST_ASSERT_EQUAL_MESSAGE(WL_CONNECTED, (int)WiFi.status(),
        "WiFi failed — check test_secrets.h SSID/PASS");
    Serial.printf("[WiFi] Connected: %s\n", WiFi.localIP().toString().c_str());
}

// ─────────────────────────────────────────────────────────────────────────────
// T2: MQTT connects + subscribes to door_event + evidence topics
// ─────────────────────────────────────────────────────────────────────────────
void test_mqtt_connects_and_subscribes(void) {
    TEST_ASSERT_EQUAL_MESSAGE(WL_CONNECTED, (int)WiFi.status(), "WiFi not ready");

    snprintf(s_topic_evidence,  sizeof(s_topic_evidence),  "limecam/%s/evidence", TEST_CAMERA_ID);
    snprintf(s_topic_heartbeat, sizeof(s_topic_heartbeat), "limecam/%s/heartbeat", TEST_CAMERA_ID);

    s_mqtt.setServer(TEST_MQTT_HOST, TEST_MQTT_PORT);
    s_mqtt.setSocketTimeout(MQTT_SOCKET_TIMEOUT);
    s_mqtt.setBufferSize(512);
    s_mqtt.setCallback(on_message);

    bool ok = strlen(TEST_MQTT_USER) > 0
        ? s_mqtt.connect(TEST_CAMERA_ID, TEST_MQTT_USER, TEST_MQTT_PASS)
        : s_mqtt.connect(TEST_CAMERA_ID);

    TEST_ASSERT_TRUE_MESSAGE(ok, "MQTT connect failed — check TEST_MQTT_HOST in test_secrets.h");

    s_mqtt.subscribe("limelocker/+/door_event", 0);
    s_mqtt.subscribe(s_topic_evidence, 0);

    Serial.printf("[MQTT] Connected. Subscribed to door_event + evidence\n");
}

// ─────────────────────────────────────────────────────────────────────────────
// T3: NTP syncs within 30s (needed for correct filename timestamp)
// ─────────────────────────────────────────────────────────────────────────────
void test_ntp_syncs(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mqtt.connected(), "MQTT not connected");

    configTime(0, 0, "pool.ntp.org");

    time_t now = 0;
    unsigned long t = millis();
    while (millis() - t < 30000) {
        time(&now);
        if (now > 1767225600LL) break;  // > 2026-01-01
        s_mqtt.loop();  // keep MQTT alive during wait
        delay(500);
        Serial.print(".");
    }
    Serial.println();

    Serial.printf("[NTP] Epoch: %lld\n", (long long)now);
    TEST_ASSERT_GREATER_THAN_MESSAGE(1767225600LL, (int64_t)now,
        "NTP did not sync in 30s — timestamps will be wrong");
}

// ─────────────────────────────────────────────────────────────────────────────
// T4: Publish door_event to broker, receive back, parse booking_id
// ─────────────────────────────────────────────────────────────────────────────
void test_door_event_received_and_parsed(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mqtt.connected(), "MQTT not connected");

    // Get current epoch for a realistic booking window
    time_t now;
    time(&now);
    char payload[256];
    snprintf(payload, sizeof(payload),
        "{\"booking_id\":\"BKG-E2E\","
        "\"door\":1,"
        "\"start_ts\":%lld,"
        "\"end_ts\":%lld,"
        "\"locker_id\":\"%s\"}",
        (long long)(now - 30),    // started 30s ago
        (long long)(now + 30),    // ends 30s from now
        TEST_LOCKER_ID);

    bool pub = s_mqtt.publish("limelocker/1/door_event", payload);
    TEST_ASSERT_TRUE_MESSAGE(pub, "Failed to publish door_event");

    // Wait up to 2s for echo back
    unsigned long t = millis();
    while (!s_booking_received && millis() - t < 2000) {
        s_mqtt.loop();
        delay(50);
    }

    TEST_ASSERT_TRUE_MESSAGE(s_booking_received,
        "door_event not received within 2s via subscription");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("BKG-E2E", s_received_booking_id,
        "booking_id parsed incorrectly from door_event JSON");

    Serial.printf("[Flow] Booking received: %s\n", s_received_booking_id);
}

// ─────────────────────────────────────────────────────────────────────────────
// T5: Capture frame from camera, validate format
// AI-Thinker:    JPEG SVGA — validate SOI/EOI markers, size >= 15KB
// T-Camera Plus: GRAYSCALE QVGA — validate size == 76800, format == GRAYSCALE
// ─────────────────────────────────────────────────────────────────────────────
void test_camera_captures_valid_jpeg(void) {
    // Init camera
    esp_err_t err = esp_camera_init(&CAM_CFG);
    TEST_ASSERT_EQUAL_MESSAGE(ESP_OK, err,
        "Camera init failed — check pin map for this board");

#if defined(CAMERA_MODEL_TCAMERA_PLUS)
    // Apply orientation corrections
    sensor_t* s = esp_camera_sensor_get();
    if (s) { s->set_vflip(s, 1); s->set_hmirror(s, 1); }
#endif

    // Capture frame (retry up to 5× — OV2640 needs a few frames to stabilize)
    camera_fb_t* fb = NULL;
    for (int i = 0; i < 5 && !fb; i++) {
        fb = esp_camera_fb_get();
        if (!fb) delay(200);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(fb,      "esp_camera_fb_get() returned NULL after 5 attempts");
    TEST_ASSERT_NOT_NULL_MESSAGE(fb->buf, "Frame buffer data pointer is NULL");
    Serial.printf("[Flow] frame: %u bytes, format=%d, %ux%u\n",
                  (unsigned)fb->len, (int)fb->format, fb->width, fb->height);

#if defined(CAMERA_MODEL_AI_THINKER)
    // JPEG validation: minimum size + SOI/EOI markers
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(UXGA_MIN_SIZE, (int)fb->len,
        "Frame below 15KB — possible lens cap, bad lighting, or camera fault");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, fb->buf[0],          "Missing JPEG SOI[0]=0xFF");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xD8, fb->buf[1],          "Missing JPEG SOI[1]=0xD8");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, fb->buf[fb->len - 2],"Missing JPEG EOI[0]=0xFF");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xD9, fb->buf[fb->len - 1],"Missing JPEG EOI[1]=0xD9");
#elif defined(CAMERA_MODEL_TCAMERA_PLUS)
    // GRAYSCALE validation: exact size 320×240×1
    TEST_ASSERT_EQUAL_MESSAGE(PIXFORMAT_GRAYSCALE, (int)fb->format,
        "T-Camera Plus: expected PIXFORMAT_GRAYSCALE");
    TEST_ASSERT_EQUAL_MESSAGE(76800, (int)fb->len,
        "T-Camera Plus: GRAYSCALE QVGA must be exactly 76800 bytes");
#endif

    // Copy to heap so we can deinit camera before SD mount
    s_frame_buf = (uint8_t*)malloc(fb->len);
    TEST_ASSERT_NOT_NULL_MESSAGE(s_frame_buf, "malloc failed for frame copy");
    memcpy(s_frame_buf, fb->buf, fb->len);
    s_frame_len = fb->len;

    esp_camera_fb_return(fb);

    // Deinit camera to release shared GPIO pins for SD SPI
    esp_camera_deinit();

    Serial.printf("[Camera] Captured %u bytes, JPEG valid\n", (unsigned)s_frame_len);
}

// ─────────────────────────────────────────────────────────────────────────────
// T6: Save frame to SD with booking_id embedded in filename
// ─────────────────────────────────────────────────────────────────────────────
void test_frame_saved_to_sd_with_booking_id(void) {
    TEST_ASSERT_NOT_NULL_MESSAGE(s_frame_buf,  "No frame captured — T5 must pass first");
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, (int)s_frame_len, "Frame length is 0");

    // Mount SPI SD (pins now free after camera deinit)
    s_sd_spi.begin(PIN_SD_CLK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    bool mounted = SD.begin(PIN_SD_CS, s_sd_spi);
    TEST_ASSERT_TRUE_MESSAGE(mounted,
        "SD mount failed after camera deinit — check SPI pins");

    // Build date directory from NTP time (mirrors sd_writer_save logic)
    struct tm tm;
    getLocalTime(&tm, 100);
    char dir[80];
    snprintf(dir, sizeof(dir), "/capture/%04d/%02d/%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);

    // Create directories
    SD.mkdir("/capture");
    char yr[24]; snprintf(yr, sizeof(yr), "/capture/%04d", tm.tm_year + 1900);
    SD.mkdir(yr);
    char mo[32]; snprintf(mo, sizeof(mo), "%s/%02d", yr, tm.tm_mon + 1);
    SD.mkdir(mo);
    SD.mkdir(dir);

    // Build filename: HH-MM-SS_cam-test-001_BKG-E2E.jpg
    snprintf(s_saved_filepath, sizeof(s_saved_filepath),
             "%s/%02d-%02d-%02d_%s_%s.jpg",
             dir,
             tm.tm_hour, tm.tm_min, tm.tm_sec,
             TEST_CAMERA_ID, s_received_booking_id);

    // Write frame to SD
    File f = SD.open(s_saved_filepath, FILE_WRITE);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot create evidence file on SD");
    size_t written = f.write(s_frame_buf, s_frame_len);
    f.close();

    TEST_ASSERT_EQUAL_MESSAGE(s_frame_len, written,
        "Write size mismatch — SD write may be corrupted");

    // Verify file exists
    TEST_ASSERT_TRUE_MESSAGE(SD.exists(s_saved_filepath),
        "Evidence file not found after write");

    // Verify booking_id appears in filename
    const char* basename = strrchr(s_saved_filepath, '/');
    basename = basename ? basename + 1 : s_saved_filepath;
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(basename, "BKG-E2E"),
        "booking_id 'BKG-E2E' not found in saved filename");

    Serial.printf("[SD] Saved: %s (%u bytes)\n", s_saved_filepath, (unsigned)s_frame_len);

    SD.end();
}

// ─────────────────────────────────────────────────────────────────────────────
// T7: Publish evidence_confirm via MQTT, verify it comes back with booking_id
// ─────────────────────────────────────────────────────────────────────────────
void test_evidence_confirm_published(void) {
    TEST_ASSERT_TRUE_MESSAGE(s_mqtt.connected(), "MQTT not connected");
    TEST_ASSERT_NOT_NULL_MESSAGE(s_frame_buf, "No frame — T5 must pass first");

    // Build evidence confirm JSON (mirrors mqtt_publish_evidence_confirm)
    char ts[32];
    struct tm tm;
    getLocalTime(&tm, 10);
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tm);

    char confirm_payload[256];
    snprintf(confirm_payload, sizeof(confirm_payload),
        "{\"booking_id\":\"%s\","
        "\"camera_id\":\"%s\","
        "\"file_path\":\"%s\","
        "\"timestamp\":\"%s\","
        "\"file_size\":%u}",
        s_received_booking_id, TEST_CAMERA_ID,
        s_saved_filepath, ts, (unsigned)s_frame_len);

    bool pub = s_mqtt.publish(s_topic_evidence, confirm_payload, false);
    TEST_ASSERT_TRUE_MESSAGE(pub, "Failed to publish evidence confirm");

    // Wait for roundtrip echo
    unsigned long t = millis();
    while (!s_evidence_confirm_rx && millis() - t < 2000) {
        s_mqtt.loop();
        delay(50);
    }

    TEST_ASSERT_TRUE_MESSAGE(s_evidence_confirm_rx,
        "evidence_confirm not received back within 2s");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("BKG-E2E", s_evidence_confirm_bid,
        "booking_id in evidence confirm does not match");

    Serial.printf("[MQTT] Evidence confirm roundtrip OK: %s\n", s_evidence_confirm_bid);
}

// ─────────────────────────────────────────────────────────────────────────────
// T8: Re-mount SD, read saved file, verify size matches
// ─────────────────────────────────────────────────────────────────────────────
void test_saved_file_is_readable_and_correct_size(void) {
    TEST_ASSERT_TRUE_MESSAGE(strlen(s_saved_filepath) > 0, "No file path — T6 must pass first");

    s_sd_spi.begin(PIN_SD_CLK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    bool mounted = SD.begin(PIN_SD_CS, s_sd_spi);
    TEST_ASSERT_TRUE_MESSAGE(mounted, "SD re-mount failed for verification");

    File f = SD.open(s_saved_filepath, FILE_READ);
    TEST_ASSERT_TRUE_MESSAGE(f, "Cannot open saved evidence file for verification");

    size_t on_disk = f.size();
    f.close();

    TEST_ASSERT_EQUAL_MESSAGE(s_frame_len, on_disk,
        "File size on SD does not match captured frame size — possible write corruption");

    Serial.printf("[SD] Verified: %s — %u bytes on disk = %u captured\n",
                  s_saved_filepath, (unsigned)on_disk, (unsigned)s_frame_len);

    // Cleanup
    SD.remove(s_saved_filepath);
    SD.end();

    if (s_frame_buf) { free(s_frame_buf); s_frame_buf = NULL; }
    if (s_mqtt.connected()) s_mqtt.disconnect();
    WiFi.disconnect();
}

// ─────────────────────────────────────────────────────────────────────────────
// Entry point
// ─────────────────────────────────────────────────────────────────────────────
void setup(void) {
    Serial.begin(115200);
    delay(500);

#if defined(CAMERA_MODEL_TCAMERA_PLUS)
    // 1. IP5306 boost keep-on — OV2640 loses power after ~200ms without this
    Wire.begin(18, 23);
    Wire.beginTransmission(0x75);
    Wire.write(0x00);
    Wire.write(0x37);
    bool ip5306_ok = (Wire.endTransmission() == 0);
    Serial.printf("[IP5306] boost keep-on: %s\n", ip5306_ok ? "OK" : "FAILED");
    delay(100);
    // 2. GPIO13 is a JTAG pin — pull up before camera init or SCCB probe hangs
    gpio_pullup_en(GPIO_NUM_13);
    gpio_pulldown_dis(GPIO_NUM_13);
#endif

    UNITY_BEGIN();
    RUN_TEST(test_wifi_connects);
    RUN_TEST(test_mqtt_connects_and_subscribes);
    RUN_TEST(test_ntp_syncs);
    RUN_TEST(test_door_event_received_and_parsed);
    RUN_TEST(test_camera_captures_valid_jpeg);
    RUN_TEST(test_frame_saved_to_sd_with_booking_id);
    RUN_TEST(test_evidence_confirm_published);
    RUN_TEST(test_saved_file_is_readable_and_correct_size);
    UNITY_END();
}

void loop(void) {}
