#include "heartbeat.h"
#include "../config.h"
#include "../core/nvs_config.h"
#include "../network/mqtt_client.h"
#include "../network/wifi_manager.h"
#include "../network/ntp_sync.h"
#include "../network/upload_manager.h"
#include "../camera/sd_writer.h"
#include "../camera/camera_driver.h"
#include <ArduinoJson.h>
#include <esp_task_wdt.h>

static bool s_initialized = false;
static unsigned long s_boot_time = 0;
static unsigned long s_last_heartbeat = 0;

// Counters tracked in this module
static uint32_t s_untagged_today = 0;
static uint8_t s_last_day = 0;

void heartbeat_init() {
    if (s_initialized) return;

    s_boot_time = millis();
    s_last_heartbeat = 0;  // Send first heartbeat immediately
    s_initialized = true;

    log_i("Heartbeat initialized (interval: %dms)", HEARTBEAT_INTERVAL_MS);
}

// Derive overall status from component health flags
static const char* derive_status() {
    // Camera failure is an error
    // WiFi/SD issues are degraded
    // Everything else is ok
    if (!wifi_is_connected()) return "degraded";
    if (!sd_writer_is_ok()) return "degraded";
    return "ok";
}

void heartbeat_loop() {
    if (!s_initialized) return;
    if (!mqtt_is_connected()) return;

    unsigned long now = millis();
    if (now - s_last_heartbeat < HEARTBEAT_INTERVAL_MS) return;
    s_last_heartbeat = now;

    // Reset daily untagged counter at midnight
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10)) {
        if (timeinfo.tm_mday != s_last_day) {
            s_untagged_today = 0;
            s_last_day = timeinfo.tm_mday;
        }
    }

    // Build canonical 18-field heartbeat JSON (AC: #6)
    JsonDocument doc;

    doc["camera_id"]         = nvs_config_get_camera_id();
    doc["status"]            = derive_status();
    doc["uptime_s"]          = (now - s_boot_time) / 1000;
    doc["wifi_rssi"]         = wifi_get_rssi();
    if (sd_writer_is_ok()) {
        doc["sd_free_pct"]   = (int)sd_writer_free_pct();
    } else {
        doc["sd_free_pct"]   = nullptr;
    }
    doc["pending_uploads"]   = upload_manager_get_pending_count();
    doc["boot_count"]        = nvs_config_get_boot_count();
    doc["brownout_count"]    = nvs_config_get_brownout_count();
    doc["wdt_reboot_count"]  = nvs_config_get_wdt_reboot_count();
    doc["uxga_fail_count"]   = nvs_config_get_uxga_fail_count();
    doc["ntp_synced"]        = ntp_is_synced();
    if (ntp_is_synced()) {
        doc["ntp_offset_ms"] = ntp_get_offset_ms();
    } else {
        doc["ntp_offset_ms"] = nullptr;
    }
    doc["firmware_version"]  = FIRMWARE_VERSION;
    doc["free_heap"]         = ESP.getFreeHeap();
    doc["free_psram"]        = ESP.getFreePsram();
    doc["untagged_today"]    = upload_manager_get_untagged_today();

    // Serialize to string
    char buf[MQTT_BUFFER_SIZE];
    size_t len = serializeJson(doc, buf, sizeof(buf));

    if (len == 0 || len >= sizeof(buf)) {
        log_e("Heartbeat JSON serialization failed (len=%u)", len);
        return;
    }

    if (mqtt_publish_heartbeat(buf)) {
        log_d("Heartbeat sent (%u bytes)", len);
    }
}
