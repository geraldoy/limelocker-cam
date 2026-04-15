#include "wifi_manager.h"
#include "../core/nvs_config.h"
#include "../core/led_status.h"
#include "../camera/sd_writer.h"
#include "mqtt_client.h"
#include <esp_task_wdt.h>
#include <WiFi.h>
#include <SD.h>

// --- Module State ---
static bool s_initialized = false;
static wifi_state_t s_wifi_state = WIFI_STATE_DISCONNECTED;
static unsigned long s_wifi_connect_start_ms = 0;
static uint8_t s_wifi_fail_count = 0;
static unsigned long s_backoff_until_ms = 0;
static int8_t s_last_rssi = 0;
static bool s_ever_connected = false;  // Track reconnect vs first connect

// --- Forward Declarations ---
static void wifi_start_sta_mode();
static void wifi_start_ap_mode();
static String derive_mac_password();

/**
 * @brief Initialize WiFi manager (AC: #5, #12)
 */
bool wifi_manager_init() {
    if (s_initialized) {
        log_w("WiFi manager already initialized");
        return true;
    }

    log_i("WiFi manager init starting");

    // Check for APMODE.txt trigger (ADR-007 mechanism #2)
    if (wifi_check_apmode_trigger()) {
        log_i("APMODE.txt found - forcing AP mode");
        wifi_start_ap_mode();
        s_initialized = true;
        return true;
    }

    // Check if we have WiFi credentials in NVS
    if (nvs_config_needs_ap_mode()) {
        log_i("No WiFi credentials in NVS - entering AP mode");
        wifi_start_ap_mode();
        s_initialized = true;
        return true;
    }

    // We have credentials - apply random boot delay then connect
    uint32_t boot_delay_ms = nvs_config_get_boot_delay_ms();
    log_i("WiFi credentials found - applying %lu ms boot delay (FR27)", boot_delay_ms);
    delay(boot_delay_ms);

    wifi_start_sta_mode();
    s_initialized = true;

    log_i("WiFi manager initialized");
    return true;
}

/**
 * @brief Non-blocking WiFi manager loop (AC: #5, #7, #11)
 * WDT compliant: yields with delay(1) every iteration
 */
void wifi_manager_loop() {
    if (!s_initialized) {
        return;
    }

    // CRITICAL: Reset WDT and yield (L1: WDT compliance)
    esp_task_wdt_reset();
    delay(1);

    switch (s_wifi_state) {
        case WIFI_STATE_CONNECTING:
            {
                unsigned long now = millis();

                // Check timeout (AC: #5)
                if (now - s_wifi_connect_start_ms >= WIFI_CONNECT_TIMEOUT_MS) {
                    log_w("WiFi connect timeout after 15s");
                    WiFi.disconnect();

                    s_wifi_fail_count++;
                    log_i("WiFi failure count: %d/%d", s_wifi_fail_count, WIFI_MAX_FAILURES);

                    // Check if we should enter AP mode (AC: #8)
                    if (s_wifi_fail_count >= WIFI_MAX_FAILURES) {
                        log_e("Too many WiFi failures (%d) - entering AP mode", s_wifi_fail_count);
                        wifi_enter_ap_mode();
                        return;
                    }

                    // Apply exponential backoff (AC: #7)
                    unsigned long backoff_ms = (1 << s_wifi_fail_count) * 1000;  // 1s, 2s, 4s, 8s...
                    if (backoff_ms > WIFI_BACKOFF_MAX_MS) {
                        backoff_ms = WIFI_BACKOFF_MAX_MS;
                    }

                    s_backoff_until_ms = now + backoff_ms;
                    s_wifi_state = WIFI_STATE_FAILURE_BACKOFF;

                    log_i("Applying %lu ms backoff before retry (failure #%d)",
                          backoff_ms, s_wifi_fail_count);
                    return;
                }

                // Poll WiFi.status() every 500ms (AC: #5)
                static unsigned long last_poll = 0;
                if (now - last_poll >= WIFI_POLL_INTERVAL_MS) {
                    last_poll = now;

                    wl_status_t status = WiFi.status();
                    if (status == WL_CONNECTED) {
                        log_i("WiFi connected! IP: %s, RSSI: %d dBm",
                              WiFi.localIP().toString().c_str(), WiFi.RSSI());

                        // Disable modem sleep (AC: #6)
                        WiFi.setSleep(false);
                        log_i("Modem sleep disabled");

                        s_last_rssi = WiFi.RSSI();
                        s_wifi_fail_count = 0;  // Reset failure counter

                        // Alert on WiFi recovery (not first connect)
                        if (s_ever_connected) {
                            mqtt_publish_alert_event("WIFI_RECOVERY", "WiFi reconnected");
                        }
                        s_ever_connected = true;

                        s_wifi_state = WIFI_STATE_CONNECTED;
                    }
                }
            }
            break;

        case WIFI_STATE_FAILURE_BACKOFF:
            {
                unsigned long now = millis();
                if (now >= s_backoff_until_ms) {
                    log_i("Backoff complete - retrying WiFi connection");
                    wifi_start_sta_mode();
                }
            }
            break;

        case WIFI_STATE_CONNECTED:
            {
                // Update RSSI periodically
                static unsigned long last_rssi_update = 0;
                unsigned long now = millis();
                if (now - last_rssi_update >= 5000) {  // Every 5 seconds
                    last_rssi_update = now;
                    if (WiFi.status() == WL_CONNECTED) {
                        s_last_rssi = WiFi.RSSI();
                    } else {
                        log_w("WiFi connection lost - reconnecting");
                        s_wifi_state = WIFI_STATE_DISCONNECTED;
                        wifi_start_sta_mode();
                    }
                }
            }
            break;

        case WIFI_STATE_AP_MODE:
            // Nothing to do in AP mode - web server handles config
            break;

        case WIFI_STATE_DISCONNECTED:
            // Should not be here - init should set state
            break;
    }
}

/**
 * @brief Check if WiFi is connected (AC: #5)
 */
bool wifi_is_connected() {
    return (s_wifi_state == WIFI_STATE_CONNECTED && WiFi.status() == WL_CONNECTED);
}

/**
 * @brief Get current WiFi state
 */
wifi_state_t wifi_get_state() {
    return s_wifi_state;
}

/**
 * @brief Get WiFi RSSI
 */
int8_t wifi_get_rssi() {
    return s_last_rssi;
}

/**
 * @brief Force entry into AP mode (AC: #8, ADR-007 mechanism #1)
 */
void wifi_enter_ap_mode() {
    log_i("Entering AP mode (ADR-007)");

    // Stop STA if running
    if (WiFi.status() != WL_DISCONNECTED) {
        WiFi.disconnect();
        delay(100);
    }

    wifi_start_ap_mode();
}

/**
 * @brief Check SD card for APMODE.txt trigger (AC: #9)
 */
bool wifi_check_apmode_trigger() {
    // Try to open APMODE.txt from SD card root
    File f = SD.open("/APMODE.txt");
    if (f) {
        f.close();
        log_i("APMODE.txt trigger file found on SD card");
        return true;
    }
    return false;
}

// ============================================================
// Internal Helper Functions
// ============================================================

/**
 * @brief Start STA mode with saved credentials
 */
static void wifi_start_sta_mode() {
    const char* ssid = nvs_config_get_wifi_ssid();
    const char* pass = "";  // Password stored internally by NVS

    if (!ssid || strlen(ssid) == 0) {
        log_e("No WiFi SSID available - cannot start STA mode");
        wifi_enter_ap_mode();
        return;
    }

    log_i("Starting WiFi connection to: %s", ssid);

    // Non-blocking WiFi.begin (AC: #5, E3)
    WiFi.begin(ssid, pass);

    s_wifi_connect_start_ms = millis();
    s_wifi_state = WIFI_STATE_CONNECTING;
}

/**
 * @brief Start AP mode with MAC-derived password (AC: #2)
 */
static void wifi_start_ap_mode() {
    const char* camera_id = nvs_config_get_camera_id();

    // Build AP SSID: "LimeCam-{camera_id}" (AC: #1)
    char ap_ssid[64];
    snprintf(ap_ssid, sizeof(ap_ssid), "%s%s", WIFI_AP_SSID_PREFIX, camera_id);

    // Derive password from MAC address (AC: #2, S1)
    String ap_password = derive_mac_password();

    log_i("Starting AP mode: SSID='%s', Password='%s'", ap_ssid, ap_password.c_str());

    // Start softAP
    if (WiFi.softAP(ap_ssid, ap_password.c_str())) {
        log_i("AP mode started successfully");
        log_i("AP IP address: %s", WiFi.softAPIP().toString().c_str());

        s_wifi_state = WIFI_STATE_AP_MODE;

        // Signal: AP mode ready (could trigger LED status)
        led_status_set(LED_OK);  // Or a different LED pattern for AP mode
    } else {
        log_e("Failed to start AP mode");
    }
}

/**
 * @brief Derive MAC-based password (AC: #2, S1)
 *
 * Format: "LC-" + last 6 hex chars of MAC address
 * Example: MAC "24:62:AB:F8:8A:F4" -> "LC-8A8AF4"
 */
static String derive_mac_password() {
    String mac = WiFi.macAddress();
    // mac format: "24:62:AB:F8:8A:F4"
    // Extract last 6 chars: "8A:F4" -> "8AF4" (wait, we need 6 hex chars)

    // Get last 3 octets (6 hex digits)
    int len = mac.length();
    String last_chars = mac.substring(len - 8);  // Get "F8:8A:F4"
    last_chars.replace(":", "");                // Remove colons -> "F88AF4"

    String password = "limecam-" + last_chars;
    // Fallback if MAC not available yet (all zeros)
    if (last_chars == "000000") {
        password = "limecam123";
    }
    log_i("Derived MAC password: %s (from MAC: %s)", password.c_str(), mac.c_str());

    return password;
}
