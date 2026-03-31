#include "ap_config_server.h"
#include "../core/nvs_config.h"
#include "../core/led_status.h"
#include "../network/wifi_manager.h"
#include "../camera/sd_writer.h"
#include <esp_task_wdt.h>
#include <WebServer.h>
#include <FS.h>
#include <LittleFS.h>
#include <SD.h>
#include <WiFi.h>

// --- Module State ---
static bool s_initialized = false;
static WebServer* s_server = NULL;
static unsigned long s_reboot_scheduled_ms = 0;
static bool s_reboot_pending = false;

// --- Forward Declarations ---
static void handle_root();
static void handle_save();
static void handle_not_found();
static String get_success_html();

/**
 * @brief Initialize AP config web server (AC: #3, #4, #10)
 */
bool ap_config_init() {
    if (s_initialized) {
        log_w("AP config server already initialized");
        return true;
    }

    // CRITICAL: Only initialize in AP mode (NFR-S7 enforcement)
    if (wifi_get_state() != WIFI_STATE_AP_MODE) {
        log_e("Refusing to start AP config server - not in AP mode (NFR-S7)");
        return false;
    }

    log_i("AP config server init starting");

    // Initialize LittleFS
    if (!LittleFS.begin(true)) {
        log_e("LittleFS initialization failed");
        return false;
    }
    log_i("LittleFS mounted");

    // Create WebServer instance
    s_server = new WebServer(80);
    if (!s_server) {
        log_e("Failed to create WebServer instance");
        return false;
    }

    // Register route handlers
    s_server->on("/", HTTP_GET, handle_root);
    s_server->on("/mac", HTTP_GET, []() {
      s_server->send(200, "text/plain", WiFi.macAddress());
    });
    s_server->on("/save", HTTP_POST, handle_save);
    s_server->onNotFound(handle_not_found);

    // Start server
    s_server->begin();
    s_initialized = true;

    log_i("AP config server started on port 80");
    return true;
}

/**
 * @brief AP config server loop (AC: #11)
 * WDT compliant: yields with delay(1) every iteration
 */
void ap_config_loop() {
    if (!s_initialized) {
        return;
    }

    // CRITICAL: Reset WDT and yield (L1: WDT compliance)
    esp_task_wdt_reset();
    delay(1);

    // Handle pending reboot
    if (s_reboot_pending) {
        if (millis() >= s_reboot_scheduled_ms) {
            log_i("Reboot timer expired - restarting ESP");
            ESP.restart();
        }
        return;  // Don't handle new requests during reboot countdown
    }

    // Handle client requests
    s_server->handleClient();
}

/**
 * @brief Check if AP config server is running
 */
bool ap_config_is_running() {
    return s_initialized;
}

/**
 * @brief Stop AP config server
 */
void ap_config_stop() {
    if (!s_initialized) {
        return;
    }

    log_i("Stopping AP config server");

    if (s_server) {
        s_server->stop();
        delete s_server;
        s_server = NULL;
    }

    LittleFS.end();
    s_initialized = false;

    log_i("AP config server stopped");
}

// ============================================================
// Route Handlers
// ============================================================

/**
 * @brief Serve config.html from LittleFS (AC: #3)
 */
static void handle_root() {
    log_i("Client requesting config.html");

    if (!LittleFS.exists("/config.html")) {
        log_e("config.html not found in LittleFS");
        s_server->send(404, "text/plain", "config.html not found");
        return;
    }

    File file = LittleFS.open("/config.html", "r");
    if (!file) {
        log_e("Failed to open config.html");
        s_server->send(500, "text/plain", "Failed to open config.html");
        return;
    }

    // Serve file with correct MIME type
    s_server->streamFile(file, "text/html");
    file.close();

    log_i("config.html served successfully");
}

/**
 * @brief Derive last-6 hex chars of MAC as uppercase string
 */
static String mac_last6() {
    String mac = WiFi.macAddress();  // "24:62:AB:F8:8A:F4"
    String raw = mac;
    raw.replace(":", "");
    return raw.substring(raw.length() - 6);  // "F88AF4"
}

/**
 * @brief Handle POST /save - save configuration to NVS
 * Only WiFi SSID + password are required. All other fields fall back to
 * MAC-derived defaults if left blank, preserving existing NVS values.
 */
static void handle_save() {
    log_i("Configuration save request received");

    // Parse form fields
    String ssid     = s_server->arg("wifi_ssid");
    String pass     = s_server->arg("wifi_password");
    String broker   = s_server->arg("mqtt_broker");
    String mqtt_user = s_server->arg("mqtt_user");
    String mqtt_pass = s_server->arg("mqtt_password");
    String camera_id = s_server->arg("camera_id");
    String locker_id = s_server->arg("locker_id");

    // Only WiFi is required
    if (ssid.length() == 0 || pass.length() == 0) {
        log_w("Validation failed - WiFi SSID or password empty");
        s_server->send(400, "text/html",
            "<html><body><h1>Validation Error</h1>"
            "<p>WiFi network name and password are required.</p>"
            "<a href='/'>Go Back</a></body></html>");
        return;
    }

    // Apply defaults for optional fields if blank
    String last6 = mac_last6();  // e.g. "F88AF4"
    String last6_lower = last6;
    last6_lower.toLowerCase();

    if (broker.length() == 0)    broker    = "mqtt.limelocker.com";
    if (mqtt_user.length() == 0) mqtt_user = "cam-" + last6_lower;
    if (mqtt_pass.length() == 0) mqtt_pass = "limecam-" + last6_lower;
    if (camera_id.length() == 0) camera_id = "CAM-" + last6;
    // locker_id may stay empty — will be set via MQTT configure command

    // Log what we're saving (without passwords)
    log_i("Saving config: SSID='%s', Broker='%s', CameraID='%s', LockerID='%s', MQTTUser='%s'",
          ssid.c_str(), broker.c_str(), camera_id.c_str(), locker_id.c_str(), mqtt_user.c_str());

    // Save to NVS — pass nullptr for locker_id if empty (preserve existing)
    bool success = nvs_config_save(
        ssid.c_str(),
        pass.c_str(),
        broker.c_str(),
        mqtt_user.c_str(),
        mqtt_pass.c_str(),
        camera_id.c_str(),
        locker_id.length() > 0 ? locker_id.c_str() : nullptr
    );

    if (!success) {
        log_e("Failed to save config to NVS");
        s_server->send(500, "text/html",
            "<html><body><h1>Save Failed</h1>"
            "<p>Failed to save configuration to NVS.</p>"
            "<a href='/'>Go Back</a></body></html>");
        return;
    }

    log_i("Config saved to NVS successfully");

    // Delete APMODE.txt if present (AC: #9)
    if (SD.exists("/APMODE.txt")) {
        if (SD.remove("/APMODE.txt")) {
            log_i("APMODE.txt deleted");
        } else {
            log_w("Failed to delete APMODE.txt");
        }
    }

    // Schedule reboot after 2 seconds (AC: #4)
    s_reboot_pending = true;
    s_reboot_scheduled_ms = millis() + 2000;

    log_i("Reboot scheduled in 2000ms");

    // Send success page
    String success_html = get_success_html();
    s_server->send(200, "text/html", success_html);
}

/**
 * @brief Handle 404 - not found
 */
static void handle_not_found() {
    log_w("404: %s", s_server->uri().c_str());
    s_server->send(404, "text/plain", "404 Not Found");
}

/**
 * @brief Generate success HTML page
 */
static String get_success_html() {
    return "<html><head><meta charset='UTF-8'>"
           "<title>Configuration Saved</title>"
           "<style>body{font-family:Arial,sans-serif;text-align:center;margin-top:50px;}"
           "h1{color:#4CAF50;}</style></head>"
           "<body><h1>✓ Configuration Saved!</h1>"
           "<p>The camera will reboot and connect to your WiFi network.</p>"
           "<p>You can close this page.</p>"
           "<script>setTimeout(function(){location.reload();},3000);</script>"
           "</body></html>";
}
