#include <Arduino.h>
#include <esp_task_wdt.h>
#include "config.h"
#include "types.h"
#include "camera/camera_driver.h"
#include "camera/sd_writer.h"
#include "core/nvs_config.h"
#include "core/led_status.h"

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

    // 6. Camera init (E4: MUST be before WiFi — contiguous PSRAM allocation)
    if (!camera_driver_init()) {
        log_e("Camera init failed! Evidence capture disabled.");
    }

    // 7. Launch camera task on Core 0 (ADR-002: Core 0 = camera owner)
    // Pass camera_id as param for motion-triggered evidence captures
    xTaskCreatePinnedToCore(camera_task, "cam", 12288, (void*)camera_id, 1, NULL, 0);
    log_i("camera_task launched on Core 0");

    // 8. WDT setup for loopTask (Core 1)
    esp_task_wdt_add(NULL);
    log_i("WDT added for loopTask");

    // Phase 1 complete — LED indicates status
    if (nvs_config_needs_ap_mode()) {
        // Still OK — will enter AP mode in Epic 2
        led_status_set(LED_OK);
    } else {
        led_status_set(LED_OK);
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

    // Heartbeat log every 5 seconds (debug: verify loop is running)
    unsigned long now = millis();
    if (now - s_last_heartbeat >= 5000) {
        s_last_heartbeat = now;
        log_i("Loop heartbeat: uptime=%lus, heap=%u, psram=%u",
              now / 1000, ESP.getFreeHeap(), ESP.getFreePsram());
    }

    // CRITICAL: Keep loop running with minimal delay
    delay(1);
}
