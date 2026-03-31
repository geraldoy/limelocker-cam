#include <Arduino.h>
#include <esp_task_wdt.h>
#include "config.h"
#include "types.h"
#include "camera/camera_driver.h"
#include "camera/sd_writer.h"
#include "core/nvs_config.h"
#include "core/led_status.h"
#include "core/heartbeat.h"
#include "core/booking_matcher.h"
#include "network/wifi_manager.h"
#include "network/mqtt_client.h"
#include "network/ntp_sync.h"
#include "network/upload_manager.h"
#include "network/ota_manager.h"
#include "web/ap_config_server.h"
#include "web/mjpeg_server.h"

QueueHandle_t g_capture_request_queue = NULL;
QueueHandle_t g_capture_result_queue = NULL;

// Phase 1: Hardware init (synchronous, ~2s)
static void phase1_hardware_init() {
    // 1. PSRAM check (FATAL if missing)
    if (!psramFound()) {
        log_e("FATAL: PSRAM not found! Cannot operate.");
        while (true) { delay(1000); }
    }
    log_i("PSRAM found: %d bytes free", ESP.getFreePsram());
    log_i("Heap: %d bytes free", ESP.getFreeHeap());
    log_i("LimeLocker-Cam v%s booting on %s...", FIRMWARE_VERSION, BOARD_NAME);

    // 2. LED status: BOOTING (visual feedback during init)
    led_status_init();

    // 3. NVS read (WiFi creds, MQTT config, camera ID)
    nvs_config_init();

    // 4. Create inter-core queues (ADR-002)
    g_capture_request_queue = xQueueCreate(5, sizeof(capture_request_t));
    g_capture_result_queue = xQueueCreate(5, sizeof(capture_result_t));
    if (g_capture_request_queue == NULL || g_capture_result_queue == NULL) {
        log_e("FATAL: Failed to create inter-core queues!");
        led_status_set(LED_ERROR);
        while (true) { delay(1000); }
    }
    log_i("Inter-core queues created");

    // 5. SD card init (before camera on boards with shared SPI, after PSRAM)
    const char* camera_id = nvs_config_get_camera_id();
    if (!sd_writer_init(camera_id)) {
        log_w("SD init failed — continuing without SD (evidence capture to RAM only)");
        // NOTE: SD format is disabled - requires smaller SD card or different card
        // Error 0x107 = SDMMC_HOST_TIMEOUT (card not responding)
    }

    // 5b. OTA manager init: check SD card for firmware.bin + validate boot partition
    // Runs before WiFi — SD OTA doesn't need network. May reboot if firmware found.
    ota_manager_init();

    // 6. Camera init (E4: MUST be before WiFi — contiguous PSRAM allocation)
    if (!camera_driver_init()) {
        log_e("Camera init failed! Evidence capture disabled.");
    }

    // 7. Launch camera task on Core 0 (ADR-002: Core 0 = camera owner)
    // Pass camera_id as param for motion-triggered evidence captures
    xTaskCreatePinnedToCore(camera_task, "cam", 12288, (void*)camera_id, 1, NULL, 0);
    log_i("camera_task launched on Core 0");

    // 8. Initialize WiFi manager (Epic 2: WiFi Manager & AP Mode)
    // This starts AP mode or WiFi connect depending on NVS credentials
    if (!wifi_manager_init()) {
        log_e("WiFi manager init failed - will retry in loop");
    }

    // 9. Initialize AP config web server (only if in AP mode)
    if (wifi_get_state() == WIFI_STATE_AP_MODE) {
        if (!ap_config_init()) {
            log_w("AP config server init failed - WiFi config via web will not work");
        }
    }

    // 10. Initialize NTP sync (non-blocking, syncs after WiFi connects)
    ntp_sync_init();

    // 11. Initialize MQTT client (connects when WiFi is ready)
    if (!mqtt_init()) {
        log_w("MQTT init failed - heartbeat/commands disabled until configured");
    }

    // 11. Initialize heartbeat module
    heartbeat_init();

    // 12. Initialize booking matcher (ring buffer + sd_reader)
    booking_matcher_init();

    // 13. Initialize upload manager (scan pending, start upload loop)
    upload_manager_init();

    // 14. Initialize MJPEG server (only in STA mode, not AP mode)
    mjpeg_server_init();

    // 12. WDT setup for loopTask (Core 1)
    esp_task_wdt_add(NULL);
    log_i("WDT added for loopTask");

    // Phase 1 complete — LED indicates status
    if (nvs_config_needs_ap_mode()) {
        // Will enter AP mode
        led_status_set(LED_OK);
    } else {
        led_status_set(LED_OK);
    }

    // 13. Boot recovery alert if boot_count > 1 (brownout/WDT reboot)
    if (nvs_config_get_boot_count() > 1) {
        char detail[64];
        snprintf(detail, sizeof(detail), "boot_count=%u", nvs_config_get_boot_count());
        mqtt_publish_alert_event("BOOT_RECOVERY", detail);
    }

    // SD swap alert if new SD detected
    if (sd_writer_is_new_sd()) {
        mqtt_publish_alert_event("SD_SWAP", "New/formatted SD card detected");
    }

    log_i("Boot complete. Entering main loop.");
}

void setup() {
    // Explicitly initialize Serial (for debug output)
    Serial.begin(115200);
    delay(100);  // Let serial initialize

    // Early boot marker (helps diagnose if serial is working)
    Serial.println();
    Serial.println("========================================");
    Serial.println("LimeLocker-Cam boot START");
    Serial.println("========================================");

    phase1_hardware_init();
}

static unsigned long s_last_heartbeat = 0;

void loop() {
    // CRITICAL: Reset WDT FIRST thing (L1: WDT compliance)
    esp_task_wdt_reset();

    // WiFi manager loop (non-blocking WiFi connect/AP mode)
    wifi_manager_loop();

    // NTP sync loop (non-blocking first sync + 1-hour resync)
    ntp_sync_loop();

    // MQTT loop (non-blocking connect/reconnect + message processing)
    mqtt_loop();

    // Heartbeat loop (30s canonical JSON publish)
    heartbeat_loop();

    // Booking matcher loop (process capture results, expire stale)
    booking_matcher_loop();

    // Upload manager loop (one upload per iteration, backoff)
    upload_manager_loop();

    // OTA manager loop (check pending MQTT OTA when pipeline is idle)
    ota_manager_loop();

    // MJPEG server loop (handle streaming clients)
    mjpeg_server_loop();

    // AP config server: start if entered AP mode via fallback, then run loop
    if (wifi_get_state() == WIFI_STATE_AP_MODE && !ap_config_is_running()) {
        mjpeg_server_stop();  // Free port 80 before AP config server starts
        ap_config_init();
    }
    ap_config_loop();

    // Heartbeat log every 5 seconds (debug: verify loop is running)
    unsigned long now = millis();
    if (now - s_last_heartbeat >= 5000) {
        s_last_heartbeat = now;
        log_i("Loop heartbeat: uptime=%lus, heap=%u, psram=%u, WiFi=%s",
              now / 1000, ESP.getFreeHeap(), ESP.getFreePsram(),
              wifi_is_connected() ? "CONNECTED" : "DISCONNECTED");
    }

    // Graceful restart check (commanded via MQTT)
    if (mqtt_restart_pending()) {
        log_i("Graceful restart executing...");
        nvs_config_flush();
        delay(500);  // Allow final MQTT publish to send
        ESP.restart();
    }

    // CRITICAL: Keep loop running with minimal delay
    delay(1);
}
