#pragma once
#include <Arduino.h>

// Config struct holding all persistent settings
typedef struct {
    char camera_id[32];
    char wifi_ssid[33];
    char wifi_pass[65];
    char mqtt_broker[64];
    char mqtt_user[32];
    char mqtt_pass[32];
    char locker_id[32];
} limecam_config_t;

// Initialize NVS: read all config, set AP mode flag if needed
// Returns true if NVS read succeeded, false on critical failure
bool nvs_config_init();

// Save new config to NVS (called by AP config web server)
// Returns true on success
bool nvs_config_save(const char* ssid, const char* pass,
                     const char* broker, const char* mqtt_user,
                     const char* mqtt_pass, const char* camera_id,
                     const char* locker_id);

// Flush RAM counters to NVS (boot count, WDT count, etc.)
// Called on clean shutdown or every NVS_FLUSH_THRESHOLD boots
void nvs_config_flush();

// Check if AP mode is needed (no WiFi credentials in NVS)
bool nvs_config_needs_ap_mode();

// Getters for config values
const char* nvs_config_get_camera_id();
const char* nvs_config_get_locker_id();
const char* nvs_config_get_wifi_ssid();
const char* nvs_config_get_mqtt_broker();

// Get boot counter value (from RAM)
uint32_t nvs_config_get_boot_count();

// Get random boot delay 1-10 seconds for WiFi connect
uint32_t nvs_config_get_boot_delay_ms();

// Increment boot counter (RAM only, caller should flush periodically)
void nvs_config_increment_boot();

// Track UXGA failure count from camera_driver
void nvs_config_set_uxga_fail_count(uint32_t count);
uint32_t nvs_config_get_uxga_fail_count();

// MQTT credential getters
const char* nvs_config_get_mqtt_user();
const char* nvs_config_get_mqtt_pass();

// Counter getters for heartbeat reporting
uint32_t nvs_config_get_brownout_count();
uint32_t nvs_config_get_wdt_reboot_count();
