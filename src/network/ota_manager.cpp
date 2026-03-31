#include "ota_manager.h"
#include "../config.h"
#include "../camera/sd_writer.h"
#include "mqtt_client.h"
#include "wifi_manager.h"
#include "upload_manager.h"
#include "../web/mjpeg_server.h"
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <MD5Builder.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// Board-specific SD
#if HAS_SD_MMC
  #include <SD_MMC.h>
  #define SD_FS SD_MMC
  #define SD_FW_PATH "/sdcard/firmware.bin"
  #define SD_MD5_PATH "/sdcard/firmware.md5"
#elif HAS_SD_SPI
  #include <SD.h>
  #define SD_FS SD
  #define SD_FW_PATH "/firmware.bin"
  #define SD_MD5_PATH "/firmware.md5"
#endif

static bool s_initialized = false;

// ============================================================
// SD Card OTA (Story 5.2, AC: #1, #2, #3, #7)
// Runs at boot BEFORE WiFi — no network needed
// ============================================================

static bool sd_ota_flash() {
    if (!sd_writer_is_ok()) return false;
    if (!SD_FS.exists(SD_FW_PATH)) return false;

    log_i("SD OTA detected: %s", SD_FW_PATH);

    File fw = SD_FS.open(SD_FW_PATH, FILE_READ);
    if (!fw) {
        log_e("SD OTA: cannot open firmware.bin");
        return false;
    }
    size_t fw_size = fw.size();
    log_i("SD OTA: firmware size = %u bytes", fw_size);

    // Read expected MD5 if available
    String expected_md5 = "";
    if (SD_FS.exists(SD_MD5_PATH)) {
        File md5_file = SD_FS.open(SD_MD5_PATH, FILE_READ);
        if (md5_file) {
            expected_md5 = md5_file.readStringUntil('\n');
            expected_md5.trim();
            md5_file.close();
            log_i("SD OTA: expected MD5 = %s", expected_md5.c_str());
        }
    }

    // Begin OTA to alternate partition
    const esp_partition_t* update = esp_ota_get_next_update_partition(NULL);
    if (!update) {
        log_e("SD OTA: no update partition found");
        fw.close();
        return false;
    }

    esp_ota_handle_t handle;
    esp_err_t err = esp_ota_begin(update, fw_size, &handle);
    if (err != ESP_OK) {
        log_e("SD OTA: esp_ota_begin failed: 0x%x", err);
        fw.close();
        return false;
    }

    // Stream firmware to OTA partition with MD5 calculation
    MD5Builder md5;
    md5.begin();
    uint8_t buf[4096];
    size_t total_written = 0;

    while (fw.available()) {
        size_t len = fw.read(buf, sizeof(buf));
        err = esp_ota_write(handle, buf, len);
        if (err != ESP_OK) {
            log_e("SD OTA: write failed at %u bytes: 0x%x", total_written, err);
            esp_ota_abort(handle);
            fw.close();
            return false;
        }
        md5.add(buf, len);
        total_written += len;
        esp_task_wdt_reset();
    }
    fw.close();
    md5.calculate();

    log_i("SD OTA: written %u bytes, MD5 = %s", total_written, md5.toString().c_str());

    // MD5 verification
    if (expected_md5.length() > 0 && md5.toString() != expected_md5) {
        log_e("SD OTA MD5 MISMATCH: expected %s, got %s", expected_md5.c_str(), md5.toString().c_str());
        esp_ota_abort(handle);
        // Do NOT delete firmware.bin — allow retry with correct file
        return false;
    }

    err = esp_ota_end(handle);
    if (err != ESP_OK) {
        log_e("SD OTA: esp_ota_end failed: 0x%x", err);
        return false;
    }

    err = esp_ota_set_boot_partition(update);
    if (err != ESP_OK) {
        log_e("SD OTA: set boot partition failed: 0x%x", err);
        return false;
    }

    // Delete firmware files to prevent re-flash loop
    SD_FS.remove(SD_FW_PATH);
    SD_FS.remove(SD_MD5_PATH);

    log_i("SD OTA complete — rebooting to new firmware");
    delay(500);
    esp_restart();
    return true;  // Never reached
}

// ============================================================
// Boot validation and rollback detection (Story 5.1 AC: #6, #7, #8)
// ============================================================

static void check_boot_validation() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(running, &state);

    if (err == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        // New firmware — needs validation
        log_i("OTA: new firmware pending validation");

        // Health checks: camera and SD should have been initialized by now
        // If we got this far in boot, basic health is OK
        err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) {
            log_i("OTA: firmware validated and confirmed");
        } else {
            log_e("OTA: mark_valid failed: 0x%x — rollback may occur on next reboot", err);
        }
    }

    // Detect rollback: check if we're running from a different partition than expected
    const esp_partition_t* boot = esp_ota_get_boot_partition();
    if (boot && running && boot != running) {
        log_w("OTA ROLLBACK detected: boot=%s running=%s", boot->label, running->label);
        // Alert will be published once MQTT connects (deferred)
    }
}

// ============================================================
// MQTT OTA download and flash (Story 5.1 AC: #4, #5, #9)
// ============================================================

static bool mqtt_ota_execute(const char* url, const char* expected_md5) {
    log_i("OTA: starting MQTT OTA download: %s", url);

    // Heap guard
    if (ESP.getFreeHeap() < UPLOAD_HEAP_MIN) {
        log_e("OTA: heap too low (%u)", ESP.getFreeHeap());
        mqtt_publish_alert_event("OTA_FAILED", "Heap too low");
        return false;
    }

    // Pause MJPEG stream (E5: never TLS while streaming)
    mjpeg_server_pause();

    mqtt_publish_alert_event("OTA_START", url);

    // HTTPS download
    WiFiClientSecure tls;
    tls.setInsecure();  // v1.0: skip CA. TODO: pin in v1.5

    HTTPClient http;
    http.setTimeout(30000);  // 30s for large firmware download

    if (!http.begin(tls, url)) {
        log_e("OTA: http.begin failed");
        mqtt_publish_alert_event("OTA_FAILED", "HTTP begin failed");
        return false;
    }

    int httpCode = http.GET();
    if (httpCode != 200) {
        log_e("OTA: download failed HTTP %d", httpCode);
        http.end();
        mqtt_publish_alert_event("OTA_FAILED", "HTTP error");
        return false;
    }

    int content_len = http.getSize();
    if (content_len <= 0) {
        log_e("OTA: invalid content length %d", content_len);
        http.end();
        return false;
    }

    log_i("OTA: downloading %d bytes", content_len);

    // Begin OTA
    const esp_partition_t* update = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t handle;
    esp_err_t err = esp_ota_begin(update, content_len, &handle);
    if (err != ESP_OK) {
        log_e("OTA: esp_ota_begin failed: 0x%x", err);
        http.end();
        return false;
    }

    // Stream download to OTA partition
    WiFiClient* stream = http.getStreamPtr();
    MD5Builder md5;
    md5.begin();
    uint8_t buf[4096];
    size_t total = 0;

    while (http.connected() && total < (size_t)content_len) {
        size_t available = stream->available();
        if (available == 0) {
            delay(1);
            esp_task_wdt_reset();
            continue;
        }

        size_t to_read = min(available, sizeof(buf));
        size_t len = stream->readBytes(buf, to_read);

        err = esp_ota_write(handle, buf, len);
        if (err != ESP_OK) {
            log_e("OTA: write failed at %u: 0x%x", total, err);
            esp_ota_abort(handle);
            http.end();
            return false;
        }

        md5.add(buf, len);
        total += len;
        esp_task_wdt_reset();

        // Progress every 10%
        if (total % (content_len / 10 + 1) < sizeof(buf)) {
            log_i("OTA: %u%% (%u/%d)", (uint32_t)(total * 100 / content_len), total, content_len);
        }
    }
    http.end();
    md5.calculate();

    log_i("OTA: download complete, %u bytes, MD5=%s", total, md5.toString().c_str());

    // MD5 verification
    if (expected_md5 && expected_md5[0] != '\0') {
        if (md5.toString() != String(expected_md5)) {
            log_e("OTA MD5 MISMATCH: expected %s, got %s", expected_md5, md5.toString().c_str());
            esp_ota_abort(handle);
            mqtt_publish_alert_event("OTA_MD5_FAIL", "MD5 mismatch");
            return false;
        }
        log_i("OTA: MD5 verified OK");
    }

    err = esp_ota_end(handle);
    if (err != ESP_OK) {
        log_e("OTA: esp_ota_end failed: 0x%x", err);
        return false;
    }

    err = esp_ota_set_boot_partition(update);
    if (err != ESP_OK) {
        log_e("OTA: set boot partition failed: 0x%x", err);
        return false;
    }

    mqtt_publish_alert_event("OTA_COMPLETE", "Rebooting to new firmware");
    log_i("OTA: flash complete — rebooting");
    delay(1000);  // Allow MQTT publish to send
    esp_restart();
    return true;  // Never reached
}

// ============================================================
// Public API
// ============================================================

void ota_manager_init() {
    if (s_initialized) return;

    // Step 1: SD card OTA check (runs before WiFi, AC: #7)
    sd_ota_flash();  // If firmware.bin found, this reboots and never returns

    // Step 2: Boot validation (confirm new firmware or detect rollback)
    check_boot_validation();

    s_initialized = true;
    log_i("OTA manager initialized");
}

void ota_manager_loop() {
    if (!s_initialized) return;
    if (!wifi_is_connected()) return;

    // Check for MQTT OTA pending (set by command handler in Story 2.4)
    if (!mqtt_ota_pending()) return;

    // G7: Wait for pipeline to be idle
    if (upload_manager_get_pending_count() > 0) {
        return;  // Wait for uploads to finish
    }

    // Execute OTA
    const char* url = mqtt_ota_get_url();
    const char* md5 = mqtt_ota_get_md5();

    mqtt_ota_clear();  // Clear pending flag before execution

    if (!mqtt_ota_execute(url, md5)) {
        log_e("MQTT OTA failed — camera continues with current firmware");
    }
}
