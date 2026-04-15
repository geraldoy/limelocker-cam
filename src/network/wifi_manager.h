#pragma once
// ============================================================
// WiFi Manager - Non-blocking WiFi connection & AP mode
// LimeLocker-Cam Story 2.1
// ============================================================

#include <Arduino.h>
#include <WiFi.h>

// --- Constants (AC: #5, #7) ---
#define WIFI_CONNECT_TIMEOUT_MS     15000   // 15s connection timeout
#define WIFI_POLL_INTERVAL_MS       500     // Poll WiFi.status() every 500ms
#define WIFI_MAX_FAILURES           5       // Consecutive failures before AP mode
#define WIFI_BACKOFF_MAX_MS         60000   // Max exponential backoff (60s)
#define WIFI_AP_SSID_PREFIX         "LimeCam-"  // AP SSID prefix

// --- WiFi States ---
typedef enum {
    WIFI_STATE_DISCONNECTED = 0,
    WIFI_STATE_CONNECTING,
    WIFI_STATE_CONNECTED,
    WIFI_STATE_AP_MODE,
    WIFI_STATE_FAILURE_BACKOFF
} wifi_state_t;

// --- Module API (AC: #1, #5, #7, #8) ---
/**
 * @brief Initialize WiFi manager
 * @return true if initialized successfully, false otherwise
 *
 * Reads NVS credentials. If none exist -> enter AP mode.
 * If credentials exist -> apply random 1-10s boot delay then start WiFi.begin().
 * Module pattern: guarded by static bool s_initialized.
 */
bool wifi_manager_init();

/**
 * @brief Non-blocking WiFi manager loop - call from Core 1 loop()
 *
 * Polls WiFi.status() every 500ms with 15s timeout.
 * Enforces exponential backoff (1s, 2s, 4s, 8s, max 60s) on failures.
 * At 5 consecutive failures -> enter AP mode.
 * On connect -> WiFi.setSleep(false), reset failure counter.
 *
 * WDT compliant: calls delay(1) and esp_task_wdt_reset() every iteration.
 */
void wifi_manager_loop();

/**
 * @brief Check if WiFi is connected
 * @return true if connected to WiFi with valid IP, false otherwise
 */
bool wifi_is_connected();

/**
 * @brief Force entry into AP mode (ADR-007 mechanism #1)
 *
 * Stops STA, starts softAP with MAC-derived password.
 * AP SSID: "LimeCam-{camera_id}"
 * AP password: "LC-" + last 6 hex chars of MAC address
 */
void wifi_enter_ap_mode();

/**
 * @brief Get current WiFi state
 * @return Current wifi_state_t
 */
wifi_state_t wifi_get_state();

/**
 * @brief Get WiFi RSSI (signal strength)
 * @return RSSI in dBm, or 0 if not connected
 */
int8_t wifi_get_rssi();

/**
 * @brief Check SD card for APMODE.txt file (ADR-007 mechanism #2)
 * @return true if file exists, false otherwise
 *
 * Called at boot to force AP mode regardless of saved credentials.
 * File is deleted after successful config save.
 */
bool wifi_check_apmode_trigger();
