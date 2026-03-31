#pragma once
#include <Arduino.h>

// MQTT constants (L2: socket timeout is NON-NEGOTIABLE)
#define MQTT_SOCKET_TIMEOUT      5       // seconds — prevents WDT crash
#define MQTT_RECONNECT_MIN_MS    5000    // 5s initial backoff
#define MQTT_RECONNECT_MAX_MS    60000   // 60s max backoff
#define MQTT_BUFFER_SIZE         512     // accommodates heartbeat JSON
#define MQTT_PORT_DEFAULT        1883

// Alert rate limiting
#define MQTT_ALERT_COOLDOWN_MS   300000  // 5 minutes per alert type

// Initialize MQTT client: configure broker from NVS, set callback, socket timeout
// Call only after WiFi is connected
bool mqtt_init();

// Non-blocking MQTT loop: call mqtt.loop(), handle reconnection with backoff
// WDT compliant: includes delay(1) yield
void mqtt_loop();

// Check MQTT connection state
bool mqtt_is_connected();

// Check if graceful restart has been commanded
bool mqtt_restart_pending();

// Publish helpers with QoS support
bool mqtt_publish_heartbeat(const char* payload);   // QoS 0
bool mqtt_publish_evidence(const char* payload);     // QoS 1

// Alert publishing with rate limiting (max 1 per type per 5 min)
// alert_type: "WIFI_RECOVERY", "SD_ERROR", "BOOT_RECOVERY", "SD_SWAP", etc.
bool mqtt_publish_alert_event(const char* alert_type, const char* details);

// Evidence upload confirmation (called by Upload Manager after successful PUT)
bool mqtt_publish_evidence_confirm(const char* booking_id, const char* file_path, uint32_t file_size);

// OTA pending flag — set by command handler, read by OTA Manager (Epic 5)
bool mqtt_ota_pending();
const char* mqtt_ota_get_url();
const char* mqtt_ota_get_md5();
void mqtt_ota_clear();

// Generic publish
bool mqtt_publish(const char* topic, const char* payload, bool retained, uint8_t qos);
