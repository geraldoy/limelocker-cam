#pragma once
// ============================================================
// AP Config Web Server - Configuration portal for LimeLocker-Cam
// LimeLocker-Cam Story 2.1
// ============================================================

#include <Arduino.h>
#include <WebServer.h>

// --- Module API (AC: #3, #4, #10) ---
/**
 * @brief Initialize AP config web server
 * @return true if initialized successfully, false otherwise
 *
 * Starts WebServer on port 80 ONLY when in AP mode (NFR-S7).
 * Serves config.html from SPIFFS on GET /.
 * Handles POST /save to save configuration to NVS.
 *
 * Module pattern: guarded by static bool s_initialized.
 * Must NOT be initialized during normal STA mode (NFR-S7 enforcement).
 */
bool ap_config_init();

/**
 * @brief AP config server loop - call from Core 1 loop()
 *
 * Non-blocking. Handles client requests.
 * WDT compliant: calls delay(1) and esp_task_wdt_reset() every iteration.
 */
void ap_config_loop();

/**
 * @brief Check if AP config server is running
 * @return true if server is initialized and running, false otherwise
 */
bool ap_config_is_running();

/**
 * @brief Stop AP config server
 *
 * Called when transitioning from AP mode to STA mode.
 * Stops web server and closes all client connections.
 */
void ap_config_stop();
