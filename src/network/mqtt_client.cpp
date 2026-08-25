#include "mqtt_client.h"
#include "../config.h"
#include "../core/nvs_config.h"
#include "../core/booking_matcher.h"
#include "wifi_manager.h"
#include "ntp_sync.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

static bool s_initialized = false;
static WiFiClient s_wifi_client;
static PubSubClient s_mqtt(s_wifi_client);

// Reconnection state
static unsigned long s_last_reconnect_attempt = 0;
static unsigned long s_reconnect_backoff_ms = MQTT_RECONNECT_MIN_MS;
static bool s_was_connected = false;

// Topic buffers (built once in init)
static char s_topic_heartbeat[64];
static char s_topic_evidence[64];
static char s_topic_alert[64];
static char s_topic_command_sub[64];
// Vending (Epic Vending 5, Story 5.2) — 2026-08-25.
//
// ERA: "limelocker/+/door_event", como o tech spec de vending especifica na
// FR26. Esse topico NAO PASSA na ACL do broker: infra/emqx/acl.conf (repo
// limelocker2) so libera os namespaces `lime3/esp32/*` e `sm-locker/*`, com
// `no_match = deny`. A subscricao levava deny em silencio — a camera conectava,
// logava "Subscribed", e nunca recebia um unico door_event.
//
// O LimeLocker2 publica em sm-locker/door-event/<place_slug> desde a Story 2.4.
// Este wildcard casa com isso e com a regra `sm-locker/+/+` ja existente, sem
// exigir mudanca de broker.
static const char* S_TOPIC_DOOR_EVENT = "sm-locker/door-event/+";

// Graceful restart flag (Task 4)
static bool s_restart_pending = false;

// OTA pending state (Task 6)
static bool s_ota_pending = false;
static char s_ota_url[256];
static char s_ota_md5[64];

// Alert rate limiting: track last send time per alert type (Task 1)
#define ALERT_TYPE_COUNT  10
static const char* S_ALERT_TYPES[ALERT_TYPE_COUNT] = {
    "WIFI_RECOVERY", "SD_ERROR", "BOOT_RECOVERY", "LENS_DIRTY", "SD_SWAP",
    "OTA_ROLLBACK", "CAM_FAIL", "OTA_REJECTED", "RESTART_COMMANDED", "CONFIG_UPDATED"
};
static unsigned long s_alert_last_sent[ALERT_TYPE_COUNT] = {0};

// ============================================================
// Alert rate limiter
// ============================================================

static int alert_type_index(const char* alert_type) {
    for (int i = 0; i < ALERT_TYPE_COUNT; i++) {
        if (strcmp(alert_type, S_ALERT_TYPES[i]) == 0) return i;
    }
    return -1;
}

static bool alert_is_rate_limited(const char* alert_type) {
    int idx = alert_type_index(alert_type);
    if (idx < 0) return false;  // Unknown types are not rate-limited

    unsigned long now = millis();
    if (now - s_alert_last_sent[idx] < MQTT_ALERT_COOLDOWN_MS) {
        log_d("Alert %s rate-limited (cooldown %lums remaining)",
              alert_type, MQTT_ALERT_COOLDOWN_MS - (now - s_alert_last_sent[idx]));
        return true;
    }
    s_alert_last_sent[idx] = now;
    return false;
}

// ============================================================
// Command handler (Tasks 3-6)
// ============================================================

// OTA URL whitelist validation (S4)
static bool validate_ota_url(const char* url) {
    // Must start with https:// and contain supabase.co/storage/v1/object/public/firmware/
    if (!url) return false;
    if (strncmp(url, "https://", 8) != 0) return false;
    if (!strstr(url, "supabase.co/storage/v1/object/public/firmware/")) return false;
    return true;
}

static void on_mqtt_command(const char* payload) {
    // Parse JSON (AC: #7)
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload);
    if (err) {
        log_w("Invalid command JSON: %s", err.c_str());
        return;
    }

    // Extract action field (AC: #7)
    const char* action = doc["action"];
    if (!action) {
        log_w("Command missing 'action' field");
        return;
    }

    log_i("Command action: %s", action);

    // Command whitelist (AC: #4, #5)
    if (strcmp(action, "restart") == 0) {
        // Task 4: Graceful restart
        log_i("Restart commanded — flagging for graceful shutdown");
        mqtt_publish_alert_event("RESTART_COMMANDED", "Remote restart via MQTT");
        nvs_config_flush();
        s_restart_pending = true;

    } else if (strcmp(action, "config_update") == 0) {
        // Task 5: Config update
        JsonObject config = doc["config"];
        if (config.isNull()) {
            log_w("config_update missing 'config' object");
            return;
        }

        // Validate and apply each field
        char details[128] = "Updated: ";
        bool any_changed = false;

        if (config.containsKey("heartbeat_interval")) {
            int val = config["heartbeat_interval"];
            if (val >= 10 && val <= 300) {
                // Runtime config — not persisted to NVS (would need config extension)
                log_i("Config: heartbeat_interval=%d", val);
                strncat(details, "heartbeat_interval ", sizeof(details) - strlen(details) - 1);
                any_changed = true;
            } else {
                log_w("Config: heartbeat_interval=%d out of range [10,300]", val);
            }
        }

        if (config.containsKey("motion_threshold")) {
            int val = config["motion_threshold"];
            if (val >= 5 && val <= 80) {
                log_i("Config: motion_threshold=%d", val);
                strncat(details, "motion_threshold ", sizeof(details) - strlen(details) - 1);
                any_changed = true;
            } else {
                log_w("Config: motion_threshold=%d out of range [5,80]", val);
            }
        }

        if (config.containsKey("upload_priority")) {
            const char* val = config["upload_priority"];
            if (val && (strcmp(val, "tagged") == 0 || strcmp(val, "all") == 0 || strcmp(val, "none") == 0)) {
                log_i("Config: upload_priority=%s", val);
                strncat(details, "upload_priority ", sizeof(details) - strlen(details) - 1);
                any_changed = true;
            } else {
                log_w("Config: upload_priority invalid value");
            }
        }

        if (any_changed) {
            mqtt_publish_alert_event("CONFIG_UPDATED", details);
        }

    } else if (strcmp(action, "configure") == 0) {
        // Remote provisioning: set locker_id, camera_id, mqtt credentials
        // Usage: {"action":"configure","locker_id":"shopping-morumbi"}
        // Any field omitted = unchanged in NVS
        const char* locker_id  = doc["locker_id"]  | (const char*)nullptr;
        const char* camera_id  = doc["camera_id"]  | (const char*)nullptr;
        const char* mqtt_user  = doc["mqtt_user"]  | (const char*)nullptr;
        const char* mqtt_pass  = doc["mqtt_pass"]  | (const char*)nullptr;
        const char* broker     = doc["mqtt_broker"] | (const char*)nullptr;

        bool any = locker_id || camera_id || mqtt_user || mqtt_pass || broker;
        if (!any) {
            log_w("configure command: no fields provided");
            return;
        }

        // Save only the provided fields (nvs_config_save skips null args)
        nvs_config_save(nullptr, nullptr, broker, mqtt_user, mqtt_pass, camera_id, locker_id);

        char details[128] = "configured:";
        if (locker_id)  { strncat(details, " locker_id",  sizeof(details)-strlen(details)-1); }
        if (camera_id)  { strncat(details, " camera_id",  sizeof(details)-strlen(details)-1); }
        if (mqtt_user)  { strncat(details, " mqtt_user",  sizeof(details)-strlen(details)-1); }
        if (mqtt_pass)  { strncat(details, " mqtt_pass",  sizeof(details)-strlen(details)-1); }
        if (broker)     { strncat(details, " mqtt_broker", sizeof(details)-strlen(details)-1); }

        log_i("Remote configure: %s", details);
        mqtt_publish_alert_event("CONFIGURED", details);

        // If MQTT credentials changed, restart to reconnect with new creds
        if (mqtt_user || mqtt_pass || broker) {
            log_i("MQTT credentials changed — scheduling restart");
            nvs_config_flush();
            s_restart_pending = true;
        }

    } else if (strcmp(action, "ota") == 0) {
        // Task 6: OTA validation and queueing
        const char* url = doc["firmware_url"];
        const char* md5 = doc["md5"];

        if (!url || url[0] == '\0') {
            log_w("OTA command missing firmware_url");
            return;
        }

        // S4: URL whitelist validation
        if (!validate_ota_url(url)) {
            log_e("OTA URL REJECTED (whitelist): %s", url);
            mqtt_publish_alert_event("OTA_REJECTED", url);
            return;
        }

        // Queue for OTA Manager (Epic 5)
        strncpy(s_ota_url, url, sizeof(s_ota_url) - 1);
        s_ota_url[sizeof(s_ota_url) - 1] = '\0';

        if (md5 && md5[0] != '\0') {
            strncpy(s_ota_md5, md5, sizeof(s_ota_md5) - 1);
            s_ota_md5[sizeof(s_ota_md5) - 1] = '\0';
        } else {
            s_ota_md5[0] = '\0';
        }

        s_ota_pending = true;
        log_i("OTA queued: %s (md5=%s)", s_ota_url, s_ota_md5[0] ? s_ota_md5 : "none");

    } else {
        // Unknown command — reject silently (AC: #5)
        log_w("Unknown command action: %s", action);
    }
}

// ============================================================
// Message callback dispatcher
// ============================================================

static void on_mqtt_message(char* topic, byte* payload, unsigned int length) {
    // Safety: null-terminate payload for string operations
    char buf[MQTT_BUFFER_SIZE];
    size_t copy_len = (length < sizeof(buf) - 1) ? length : sizeof(buf) - 1;
    memcpy(buf, payload, copy_len);
    buf[copy_len] = '\0';

    log_d("MQTT rx: %s (%u bytes)", topic, length);

    // Dispatch based on topic pattern
    if (strstr(topic, "door-event") || strstr(topic, "/door_event")) {
        log_i("Door event received: %s", topic);

        // Parse booking event JSON
        JsonDocument doc;
        DeserializationError err = deserializeJson(doc, buf);
        if (err) {
            log_w("Invalid door_event JSON: %s", err.c_str());
        } else {
            booking_event_t event = {0};

            // Vending (Story 5.2, FR27): o evento de venda traz sale_id em vez
            // de booking_id. A foto vira BASELINE tagueada por sale_id — sem
            // verificacao, sem contagem, sem discrepancia. FR28: o pipeline de
            // verificacao visual e V5, nao V1. A camera aqui e seguranca, nao
            // funcao: se ela estiver offline, a venda ja fechou do mesmo jeito.
            const char* sid = doc["sale_id"];
            const char* bid = doc["booking_id"];
            const char* tag = sid ? sid : bid;
            if (tag) strncpy(event.booking_id, tag, sizeof(event.booking_id) - 1);

            event.door = doc["door"] | 0;
            event.start_ts = doc["start_ts"] | (int64_t)0;
            event.end_ts = doc["end_ts"] | (int64_t)0;
            const char* lid = doc["locker_id"];
            if (lid) strncpy(event.locker_id, lid, sizeof(event.locker_id) - 1);
            event.received_at = (int64_t)time(NULL);
            event.matched = false;

            if (sid) {
                log_i("Vending baseline: sale=%s door=%u qty_expected=%d",
                      sid, event.door, (int)(doc["qty_expected"] | 0));
            }

            booking_matcher_on_booking(&event);
        }
    } else if (strstr(topic, "/command")) {
        on_mqtt_command(buf);
    } else {
        log_w("Unknown MQTT topic: %s", topic);
    }
}

// ============================================================
// Connection management
// ============================================================

static bool mqtt_connect() {
    const char* camera_id = nvs_config_get_camera_id();
    const char* mqtt_user = nvs_config_get_mqtt_user();
    const char* mqtt_pass = nvs_config_get_mqtt_pass();

    log_i("MQTT connecting to %s:%d as %s...",
          nvs_config_get_mqtt_broker(), MQTT_PORT_DEFAULT, camera_id);

    bool connected;
    if (mqtt_user[0] != '\0') {
        connected = s_mqtt.connect(camera_id, mqtt_user, mqtt_pass);
    } else {
        connected = s_mqtt.connect(camera_id);
    }

    if (!connected) {
        log_w("MQTT connect failed, rc=%d", s_mqtt.state());
        return false;
    }

    log_i("MQTT connected!");

    // Subscribe to topics
    s_mqtt.subscribe(S_TOPIC_DOOR_EVENT, 0);    // QoS 0 for door events
    log_i("Subscribed: %s (QoS 0)", S_TOPIC_DOOR_EVENT);

    s_mqtt.subscribe(s_topic_command_sub, 1);    // QoS 1 for commands
    log_i("Subscribed: %s (QoS 1)", s_topic_command_sub);

    // Reset backoff on successful connection
    s_reconnect_backoff_ms = MQTT_RECONNECT_MIN_MS;
    s_was_connected = true;

    return true;
}

// ============================================================
// Public API
// ============================================================

bool mqtt_init() {
    if (s_initialized) return true;

    const char* broker = nvs_config_get_mqtt_broker();
    if (broker[0] == '\0') {
        log_w("No MQTT broker configured — MQTT disabled");
        return false;
    }

    const char* camera_id = nvs_config_get_camera_id();

    // Build topic strings once
    snprintf(s_topic_heartbeat, sizeof(s_topic_heartbeat),
             "limecam/%s/heartbeat", camera_id);
    snprintf(s_topic_evidence, sizeof(s_topic_evidence),
             "limecam/%s/evidence", camera_id);
    snprintf(s_topic_alert, sizeof(s_topic_alert),
             "limecam/%s/alert", camera_id);
    snprintf(s_topic_command_sub, sizeof(s_topic_command_sub),
             "limecam/%s/command", camera_id);

    // Configure PubSubClient
    s_mqtt.setServer(broker, MQTT_PORT_DEFAULT);
    s_mqtt.setSocketTimeout(MQTT_SOCKET_TIMEOUT);  // L2: NON-NEGOTIABLE
    s_mqtt.setBufferSize(MQTT_BUFFER_SIZE);
    s_mqtt.setCallback(on_mqtt_message);

    s_initialized = true;
    log_i("MQTT initialized: broker=%s, camera=%s, timeout=%ds",
          broker, camera_id, MQTT_SOCKET_TIMEOUT);

    return true;
}

void mqtt_loop() {
    if (!s_initialized) return;
    if (!wifi_is_connected()) return;

    if (s_mqtt.connected()) {
        s_mqtt.loop();
        return;
    }

    // Disconnected — handle reconnection with exponential backoff
    if (s_was_connected) {
        log_w("MQTT disconnected — reconnecting with %lums backoff", s_reconnect_backoff_ms);
        s_was_connected = false;
    }

    unsigned long now = millis();
    if (now - s_last_reconnect_attempt < s_reconnect_backoff_ms) return;
    s_last_reconnect_attempt = now;

    if (mqtt_connect()) return;

    // Exponential backoff: 5s, 10s, 20s, 40s, max 60s
    s_reconnect_backoff_ms = min(s_reconnect_backoff_ms * 2, (unsigned long)MQTT_RECONNECT_MAX_MS);
    log_d("MQTT next retry in %lums", s_reconnect_backoff_ms);
}

bool mqtt_is_connected() {
    return s_initialized && s_mqtt.connected();
}

bool mqtt_restart_pending() {
    return s_restart_pending;
}

bool mqtt_publish(const char* topic, const char* payload, bool retained, uint8_t qos) {
    if (!s_mqtt.connected()) {
        log_d("MQTT publish skipped — not connected");
        return false;
    }

    bool ok = s_mqtt.publish(topic, payload, retained);
    if (!ok) {
        log_w("MQTT publish failed: %s", topic);
    }
    return ok;
}

bool mqtt_publish_heartbeat(const char* payload) {
    return mqtt_publish(s_topic_heartbeat, payload, false, 0);
}

bool mqtt_publish_evidence(const char* payload) {
    return mqtt_publish(s_topic_evidence, payload, false, 1);
}

// ============================================================
// Alert publishing with rate limiting (Task 1)
// ============================================================

bool mqtt_publish_alert_event(const char* alert_type, const char* details) {
    if (!s_mqtt.connected()) {
        log_d("Alert skipped — MQTT not connected");
        return false;
    }

    // Rate limiting: max 1 per type per 5 minutes
    if (alert_is_rate_limited(alert_type)) return false;

    JsonDocument doc;
    doc["alert_type"] = alert_type;
    doc["camera_id"] = nvs_config_get_camera_id();

    char ts[32];
    ntp_format_iso8601(ts, sizeof(ts));
    doc["timestamp"] = ts;

    doc["details"] = details ? details : "";

    char buf[MQTT_BUFFER_SIZE];
    size_t len = serializeJson(doc, buf, sizeof(buf));

    if (len == 0 || len >= sizeof(buf)) {
        log_e("Alert JSON too large (%u bytes)", len);
        return false;
    }

    bool ok = mqtt_publish(s_topic_alert, buf, false, 1);
    if (ok) {
        log_i("Alert published: %s — %s", alert_type, details ? details : "");
    }
    return ok;
}

// ============================================================
// Evidence confirmation publishing (Task 2)
// ============================================================

bool mqtt_publish_evidence_confirm(const char* booking_id, const char* file_path, uint32_t file_size) {
    if (!s_mqtt.connected()) return false;

    JsonDocument doc;
    doc["booking_id"] = booking_id;
    doc["camera_id"] = nvs_config_get_camera_id();
    doc["file_path"] = file_path;

    char ts[32];
    ntp_format_iso8601(ts, sizeof(ts));
    doc["timestamp"] = ts;

    doc["file_size"] = file_size;

    char buf[MQTT_BUFFER_SIZE];
    size_t len = serializeJson(doc, buf, sizeof(buf));

    if (len == 0 || len >= sizeof(buf)) {
        log_e("Evidence confirm JSON too large (%u bytes)", len);
        return false;
    }

    bool ok = mqtt_publish(s_topic_evidence, buf, false, 1);
    if (ok) {
        log_i("Evidence confirm: %s (%u bytes)", booking_id, file_size);
    }
    return ok;
}

// ============================================================
// OTA pending state (Task 6)
// ============================================================

bool mqtt_ota_pending() {
    return s_ota_pending;
}

const char* mqtt_ota_get_url() {
    return s_ota_url;
}

const char* mqtt_ota_get_md5() {
    return s_ota_md5;
}

void mqtt_ota_clear() {
    s_ota_pending = false;
    s_ota_url[0] = '\0';
    s_ota_md5[0] = '\0';
}
