#include "nvs_config.h"
#include "../config.h"
#include <Preferences.h>

static bool s_initialized = false;
static bool s_needs_ap_mode = false;
static bool s_nvs_writes_disabled = false;

// RAM counters (batched writes per E8)
static uint32_t s_boot_count_ram = 0;
static uint32_t s_uxga_fail_count = 0;
static uint32_t s_wdt_reboot_count = 0;
static uint32_t s_brownout_count = 0;

static unsigned long s_last_boot_time = 0;
static limecam_config_t s_config = {0};

bool nvs_config_init() {
    if (s_initialized) return true;

    Preferences prefs;
    prefs.begin(NVS_NAMESPACE, false);  // read-only

    // Read camera_id
    size_t len = prefs.getString("camera_id", s_config.camera_id, sizeof(s_config.camera_id) - 1);
    if (len == 0) {
        s_config.camera_id[0] = '\0';
    }

    // Read WiFi credentials
    len = prefs.getString("wifi_ssid", s_config.wifi_ssid, sizeof(s_config.wifi_ssid) - 1);
    if (len == 0 || s_config.wifi_ssid[0] == '\0') {
        s_needs_ap_mode = true;
        log_w("No WiFi SSID in NVS — AP mode needed");
    } else {
        prefs.getString("wifi_pass", s_config.wifi_pass, sizeof(s_config.wifi_pass) - 1);
    }

    // Read MQTT config
    prefs.getString("mqtt_broker", s_config.mqtt_broker, sizeof(s_config.mqtt_broker) - 1);
    prefs.getString("mqtt_user", s_config.mqtt_user, sizeof(s_config.mqtt_user) - 1);
    prefs.getString("mqtt_pass", s_config.mqtt_pass, sizeof(s_config.mqtt_pass) - 1);

    // Read locker_id
    prefs.getString("locker_id", s_config.locker_id, sizeof(s_config.locker_id) - 1);

    // Read counters
    s_boot_count_ram = prefs.getUInt("boot_count", 0);
    s_uxga_fail_count = prefs.getUInt("uxga_fail_count", 0);
    s_wdt_reboot_count = prefs.getUInt("wdt_reboot_count", 0);
    s_brownout_count = prefs.getUInt("brownout_count", 0);

    prefs.end();

    // Increment boot counter
    s_boot_count_ram++;
    s_last_boot_time = millis();

    // Check for firmware bug indicator: reboot rate > 1/hour
    // (If uptime < 3600s but boot count keeps increasing, we're in a crash loop)
    if (s_boot_count_ram > 10) {  // Need some boots to establish pattern
        uint32_t avg_uptime = 3600000 / s_boot_count_ram;  // ms per boot if 1/hour rate
        if (avg_uptime < 300000) {  // Less than 5 min avg uptime = crash loop
            log_e("FIRMWARE BUG DETECTED: Reboot rate > 1/hour. Disabling NVS writes.");
            s_nvs_writes_disabled = true;
        }
    }

    // Set default camera_id if empty (MAC-derived, e.g. CAM-F88AF4)
    if (s_config.camera_id[0] == '\0') {
        uint64_t mac = ESP.getEfuseMac();
        uint8_t* m = (uint8_t*)&mac;
        snprintf(s_config.camera_id, sizeof(s_config.camera_id),
                 "CAM-%02X%02X%02X", m[3], m[4], m[5]);
        log_w("No camera_id in NVS — using default: %s", s_config.camera_id);
    }

    // Set default mqtt_broker if empty
    if (s_config.mqtt_broker[0] == '\0') {
        strncpy(s_config.mqtt_broker, "mqtt.limelocker.com", sizeof(s_config.mqtt_broker) - 1);
        log_w("No mqtt_broker in NVS — using default: mqtt.limelocker.com");
    }

    // Set default mqtt_user/pass if empty (MAC-derived)
    if (s_config.mqtt_user[0] == '\0') {
        uint64_t mac = ESP.getEfuseMac();
        uint8_t* m = (uint8_t*)&mac;
        snprintf(s_config.mqtt_user, sizeof(s_config.mqtt_user),
                 "cam-%02x%02x%02x", m[3], m[4], m[5]);
        log_w("No mqtt_user in NVS — using default: %s", s_config.mqtt_user);
    }
    if (s_config.mqtt_pass[0] == '\0') {
        uint64_t mac = ESP.getEfuseMac();
        uint8_t* m = (uint8_t*)&mac;
        snprintf(s_config.mqtt_pass, sizeof(s_config.mqtt_pass),
                 "limecam-%02x%02x%02x", m[3], m[4], m[5]);
        log_w("No mqtt_pass in NVS — using default (MAC-derived)");
    }

    s_initialized = true;
    log_i("NVS config loaded: boot=%u, ap_mode=%d, camera_id=%s",
          s_boot_count_ram, s_needs_ap_mode, s_config.camera_id);

    return true;
}

bool nvs_config_save(const char* ssid, const char* pass,
                     const char* broker, const char* mqtt_user,
                     const char* mqtt_pass, const char* camera_id,
                     const char* locker_id) {
    if (s_nvs_writes_disabled) {
        log_e("NVS writes disabled — firmware bug detected");
        return false;
    }

    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) {
        log_e("Failed to open NVS for writing");
        return false;
    }

    if (ssid) prefs.putString("wifi_ssid", ssid);
    if (pass) prefs.putString("wifi_pass", pass);
    if (broker) prefs.putString("mqtt_broker", broker);
    if (mqtt_user) prefs.putString("mqtt_user", mqtt_user);
    if (mqtt_pass) prefs.putString("mqtt_pass", mqtt_pass);
    if (camera_id) prefs.putString("camera_id", camera_id);
    if (locker_id) prefs.putString("locker_id", locker_id);

    prefs.end();

    // Update local cache
    if (ssid) strncpy(s_config.wifi_ssid, ssid, sizeof(s_config.wifi_ssid) - 1);
    if (camera_id) strncpy(s_config.camera_id, camera_id, sizeof(s_config.camera_id) - 1);

    // Clear AP mode flag if we now have WiFi
    if (ssid && ssid[0] != '\0') {
        s_needs_ap_mode = false;
    }

    log_i("NVS config saved");
    return true;
}

void nvs_config_flush() {
    if (s_nvs_writes_disabled) {
        log_w("NVS writes disabled — counters not flushed (log to SD instead)");
        return;
    }

    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) {
        log_e("Failed to open NVS for flush");
        return;
    }

    prefs.putUInt("boot_count", s_boot_count_ram);
    prefs.putUInt("uxga_fail_count", s_uxga_fail_count);
    prefs.putUInt("wdt_reboot_count", s_wdt_reboot_count);
    prefs.putUInt("brownout_count", s_brownout_count);

    prefs.end();
    log_d("NVS flush: boot=%u", s_boot_count_ram);
}

bool nvs_config_needs_ap_mode() {
    return s_needs_ap_mode;
}

const char* nvs_config_get_camera_id() {
    return s_config.camera_id;
}

const char* nvs_config_get_locker_id() {
    return s_config.locker_id;
}

const char* nvs_config_get_wifi_ssid() {
    return s_config.wifi_ssid;
}

const char* nvs_config_get_mqtt_broker() {
    return s_config.mqtt_broker;
}

uint32_t nvs_config_get_boot_count() {
    return s_boot_count_ram;
}

uint32_t nvs_config_get_boot_delay_ms() {
    // Random 1-10 seconds using hardware RNG
    return 1000 + (esp_random() % 9000);
}

void nvs_config_increment_boot() {
    s_boot_count_ram++;

    // Auto-flush every NVS_FLUSH_THRESHOLD boots
    if (s_boot_count_ram % NVS_FLUSH_THRESHOLD == 0) {
        nvs_config_flush();
    }
}

void nvs_config_set_uxga_fail_count(uint32_t count) {
    s_uxga_fail_count = count;
}

uint32_t nvs_config_get_uxga_fail_count() {
    return s_uxga_fail_count;
}

const char* nvs_config_get_mqtt_user() {
    return s_config.mqtt_user;
}

const char* nvs_config_get_mqtt_pass() {
    return s_config.mqtt_pass;
}

uint32_t nvs_config_get_brownout_count() {
    return s_brownout_count;
}

uint32_t nvs_config_get_wdt_reboot_count() {
    return s_wdt_reboot_count;
}
