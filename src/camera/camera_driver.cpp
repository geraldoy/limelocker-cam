#include "camera_driver.h"
#include "motion_detect.h"
#include "exif_embed.h"
#include "sd_writer.h"
#include "../config.h"
#include "../core/nvs_config.h"
#include "../network/ntp_sync.h"
#include <esp_task_wdt.h>
#include <driver/gpio.h>
#include <time.h>
#if HAS_BATTERY_MGMT
#include <Wire.h>
#endif

static bool s_initialized = false;
static uint32_t s_uxga_fail_count = 0;
static uint32_t s_consecutive_uxga_fails = 0;
static bool s_using_svga_fallback = false;

// Board-specific pre-init hooks
static void board_pre_camera_init() {
#if defined(CAMERA_MODEL_AI_THINKER)
    // AI-Thinker: PWDN GPIO 32 must be LOW to enable camera
    // Some boards have this pulled high, preventing camera from powering on
    if (PWDN_GPIO_NUM >= 0) {
        gpio_set_direction((gpio_num_t)PWDN_GPIO_NUM, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)PWDN_GPIO_NUM, 0);  // LOW = camera ON
        delay(10);  // Let camera power stabilize
        log_i("AI-Thinker: PWDN GPIO %d set LOW (camera enabled)", PWDN_GPIO_NUM);
    }
#endif

#if defined(CAMERA_MODEL_TCAMERA_PLUS)
    // GPIO 13 is a JTAG pin on T-Camera Plus — needs pullup before camera init
    gpio_pullup_en(GPIO_NUM_13);
    gpio_pulldown_dis(GPIO_NUM_13);
    log_i("T-Camera Plus: GPIO 13 pullup enabled (JTAG pin quirk)");
#endif

#if HAS_BATTERY_MGMT
    // IP5306: keep power boost on to prevent auto-shutdown
    Wire.begin(I2C_SDA, I2C_SCL);
    Wire.beginTransmission(IP5306_ADDR);
    Wire.write(IP5306_REG_SYS_CTL0);
    Wire.write(IP5306_BOOST_ON);
    Wire.endTransmission();
    log_i("IP5306: boost keep-on enabled");
#endif
}

bool camera_driver_init() {
    if (s_initialized) return true;

    // Board-specific pre-init
    board_pre_camera_init();

    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = Y2_GPIO_NUM;
    config.pin_d1 = Y3_GPIO_NUM;
    config.pin_d2 = Y4_GPIO_NUM;
    config.pin_d3 = Y5_GPIO_NUM;
    config.pin_d4 = Y6_GPIO_NUM;
    config.pin_d5 = Y7_GPIO_NUM;
    config.pin_d6 = Y8_GPIO_NUM;
    config.pin_d7 = Y9_GPIO_NUM;
    config.pin_xclk = XCLK_GPIO_NUM;
    config.pin_pclk = PCLK_GPIO_NUM;
    config.pin_vsync = VSYNC_GPIO_NUM;
    config.pin_href = HREF_GPIO_NUM;
    config.pin_sccb_sda = SIOD_GPIO_NUM;
    config.pin_sccb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn = PWDN_GPIO_NUM;
    config.pin_reset = RESET_GPIO_NUM;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode = CAMERA_GRAB_LATEST;

    // UXGA with PSRAM (E4: must allocate before WiFi)
    config.frame_size = FRAMESIZE_UXGA;
    config.jpeg_quality = 12;
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        log_e("Camera init failed: 0x%x", err);
        return false;
    }

    // Discard first 3 frames — underexposed after boot (FR4)
    for (int i = 0; i < 3; i++) {
        camera_fb_t* fb = esp_camera_fb_get();
        if (fb) {
            esp_camera_fb_return(fb);
        }
        delay(100);
    }
    log_i("Camera init OK — UXGA mode, 3 frames discarded");

    // Init flash LED only if board has one
#if HAS_LED_FLASH
    pinMode(PIN_FLASH_LED, OUTPUT);
    digitalWrite(PIN_FLASH_LED, LOW);
    log_i("Flash LED initialized on GPIO %d", PIN_FLASH_LED);
#else
    log_i("No flash LED on this board — ambient light only");
#endif

    s_initialized = true;
    return true;
}

bool validate_jpeg(const uint8_t* buf, size_t len) {
    // E1: UXGA JPEG corruption check
    if (len < UXGA_MIN_SIZE) {
        log_w("JPEG too small: %u bytes (min %d)", len, UXGA_MIN_SIZE);
        return false;
    }
    if (buf[0] != 0xFF || buf[1] != 0xD8 || buf[2] != 0xFF) {
        log_w("JPEG header invalid: %02X %02X %02X", buf[0], buf[1], buf[2]);
        return false;
    }
    if (buf[len - 2] != 0xFF || buf[len - 1] != 0xD9) {
        log_w("JPEG footer invalid: %02X %02X", buf[len - 2], buf[len - 1]);
        return false;
    }
    return true;
}

uint32_t camera_get_uxga_fail_count() {
    return s_uxga_fail_count;
}

camera_fb_t* camera_capture_evidence() {
    if (!s_initialized) {
        log_e("Camera not initialized");
        return NULL;
    }

    // E6 capture sequence (LED only on boards that have it)
#if HAS_LED_FLASH
    // 1. LED ON
    digitalWrite(PIN_FLASH_LED, HIGH);
    // 2. Wait for warmup + auto-exposure
    delay(LED_WARMUP_MS);
#endif

    camera_fb_t* fb = NULL;
    bool valid = false;

    for (int attempt = 0; attempt < MAX_RETRIES; attempt++) {
        // 3. Capture UXGA to PSRAM (never directly to SD)
        fb = esp_camera_fb_get();
        if (!fb) {
            log_e("Capture failed (attempt %d/%d)", attempt + 1, MAX_RETRIES);
            continue;
        }

        // 4. Validate JPEG (E1)
        valid = validate_jpeg(fb->buf, fb->len);
        if (valid) {
            s_consecutive_uxga_fails = 0;
            break;
        }

        log_w("JPEG validation failed (attempt %d/%d, size=%u)", attempt + 1, MAX_RETRIES, fb->len);
        s_uxga_fail_count++;
        s_consecutive_uxga_fails++;
        esp_camera_fb_return(fb);
        fb = NULL;
    }

#if HAS_LED_FLASH
    // 5. LED OFF
    digitalWrite(PIN_FLASH_LED, LOW);
    // 6. Wait for SD bus settle (GPIO 4 conflict on AI-Thinker)
    delay(LED_SD_SETTLE_MS);
#endif

    // E1: fallback to SVGA after 3 consecutive UXGA failures
    if (!valid && s_consecutive_uxga_fails >= MAX_RETRIES && !s_using_svga_fallback) {
        log_w("Falling back to SVGA after %d consecutive UXGA failures", s_consecutive_uxga_fails);
        sensor_t* sensor = esp_camera_sensor_get();
        if (sensor) {
            sensor->set_framesize(sensor, FRAMESIZE_SVGA);
            s_using_svga_fallback = true;
        }
    }

    if (!valid) {
        log_e("Evidence capture failed after %d attempts", MAX_RETRIES);
    }

    return fb;
}

// Helper: switch sensor to UXGA JPEG mode with stabilization delay
// OV2640 PLL reconfiguration takes ~100ms after resolution/format change
static void sensor_switch_to_uxga(sensor_t* sensor) {
    sensor->set_pixformat(sensor, PIXFORMAT_JPEG);
    sensor->set_framesize(sensor, s_using_svga_fallback ? FRAMESIZE_SVGA : FRAMESIZE_UXGA);
    delay(100);  // Increased delay for sensor PLL stabilization
    // Discard 2 frames to ensure full stabilization
    for (int i = 0; i < 2; i++) {
        camera_fb_t* discard = esp_camera_fb_get();
        if (discard) esp_camera_fb_return(discard);
        delay(10);
    }
}

// Helper: switch sensor back to QVGA RGB565 for motion monitoring
// RGB565 is more stable than grayscale mode switch
static void sensor_switch_to_qvga(sensor_t* sensor) {
    sensor->set_framesize(sensor, FRAMESIZE_QVGA);
    sensor->set_pixformat(sensor, PIXFORMAT_RGB565);  // Use RGB565 instead of grayscale
    delay(100);  // Sensor PLL stabilization
    // Discard 3 frames to ensure full stabilization
    for (int i = 0; i < 3; i++) {
        camera_fb_t* discard = esp_camera_fb_get();
        if (discard) esp_camera_fb_return(discard);
        delay(10);
    }
}

// Helper: perform UXGA evidence capture + SD write + queue result
static void do_evidence_capture(const char* camera_id, const char* booking_id, int64_t timestamp) {
    camera_fb_t* fb = camera_capture_evidence();

    capture_result_t result;
    memset(&result, 0, sizeof(result));
    if (booking_id) {
        strncpy(result.booking_id, booking_id, sizeof(result.booking_id) - 1);
    }
    result.timestamp = timestamp;

    if (fb) {
        // Step 7: EXIF embed in PSRAM buffer before SD write (Story 3.1)
        char ts_buf[32];
        if (ntp_is_synced()) {
            ntp_format_iso8601(ts_buf, sizeof(ts_buf));
        } else {
            log_w("EXIF using RTC time, NTP not synced");
            struct tm ti;
            if (getLocalTime(&ti, 10)) {
                strftime(ts_buf, sizeof(ts_buf), "%Y:%m:%d %H:%M:%S", &ti);
            } else {
                strcpy(ts_buf, "2026:01:01 00:00:00");
            }
        }

        static int s_exif_log_count = 0;
        unsigned long exif_start = micros();

        size_t jpeg_len = fb->len;
        // PSRAM frame buffer has capacity beyond current len (fb->buf is in PSRAM)
        // Safe headroom: EXIF adds ~300 bytes, PSRAM buffers are 200-400KB
        bool exif_ok = exif_embed(fb->buf, &jpeg_len, fb->len + 1024,
                                  camera_id, nvs_config_get_locker_id(),
                                  booking_id, ts_buf, FIRMWARE_VERSION);

        unsigned long exif_us = micros() - exif_start;

        if (exif_ok) {
            size_t exif_added = jpeg_len - fb->len;
            fb->len = jpeg_len;  // Update frame buffer length
            if (s_exif_log_count < 10) {
                log_i("EXIF embedded: %s %s %s (%u bytes added, %luus)",
                      camera_id, nvs_config_get_locker_id(),
                      booking_id ? booking_id : "", (uint32_t)exif_added, exif_us);
                s_exif_log_count++;
            }
        } else {
            log_w("EXIF embed failed — saving without EXIF");
        }

        // SD write (Story 1.3): save to /capture/YYYY/MM/DD/
        bool saved = sd_writer_save(fb->buf, fb->len, camera_id,
                                    booking_id, &result);
        result.valid = saved;
        if (saved) {
            log_i("Evidence saved: %s (%u bytes)", result.filename, fb->len);
        } else {
            result.file_size = fb->len;
            log_w("Evidence capture OK but SD write failed (%u bytes)", fb->len);
        }
        esp_camera_fb_return(fb);
    } else {
        result.file_size = 0;
        result.valid = false;
        log_e("Evidence capture failed (booking=%s)", booking_id ? booking_id : "none");
    }

    if (xQueueSend(g_capture_result_queue, &result, pdMS_TO_TICKS(100)) != pdTRUE) {
        log_e("Failed to send capture result to Core 1 queue");
    }
}

void camera_task(void* param) {
    esp_task_wdt_add(NULL);
    const char* camera_id = (const char*)param;
    log_i("camera_task started on Core %d (camera_id=%s)", xPortGetCoreID(), camera_id);

    // CRITICAL: Check if camera was actually initialized
    // If camera_driver_init() failed, s_initialized will be false
    // Accessing sensor without camera init causes LoadProhibited panic
    if (!s_initialized) {
        log_e("Camera NOT initialized — camera_task entering idle mode");
        log_e("Evidence capture and motion detection DISABLED");
        // Task must continue to exist, but do nothing
        // CRITICAL: Reset WDT frequently (L1: WDT compliance)
        while (true) {
            esp_task_wdt_reset();
            delay(10);  // Short delay to prevent WDT timeout
        }
    }

    // TEMPORARY: Disable motion detection to verify basic camera functionality
    // Will re-enable after confirming UXGA captures work
    bool motion_enabled = false;  // motion_detect_init();
    log_w("Motion detection DISABLED (debugging camera captures)");

    // Keep camera in UXGA JPEG mode for now
    sensor_t* sensor = esp_camera_sensor_get();
    bool in_qvga_mode = false;
    if (sensor) {
        log_i("Camera remaining in UXGA JPEG mode");
    }

    unsigned long last_motion_frame = 0;

    while (true) {
        esp_task_wdt_reset();

        // Priority 1: Check for capture requests from Core 1 (booking-triggered)
        capture_request_t request;
        if (xQueueReceive(g_capture_request_queue, &request, 0) == pdTRUE) {
            log_i("Capture request: booking=%s door=%d", request.booking_id, request.door);

            // Switch to UXGA JPEG for evidence capture (with stabilization)
            if (in_qvga_mode && sensor) {
                sensor_switch_to_uxga(sensor);
                in_qvga_mode = false;
            }

            do_evidence_capture(camera_id, request.booking_id, request.timestamp);

            // Switch back to QVGA grayscale for motion monitoring
            if (motion_enabled && sensor) {
                sensor_switch_to_qvga(sensor);
                in_qvga_mode = true;
            }

            delay(1);  // Yield after capture
            continue;
        }

        // Priority 2: Motion detection loop (~5fps)
        if (motion_enabled && in_qvga_mode) {
            unsigned long now = millis();
            if (now - last_motion_frame >= MOTION_FRAME_INTERVAL_MS) {
                last_motion_frame = now;

                // Capture QVGA grayscale frame for motion analysis
                camera_fb_t* fb = esp_camera_fb_get();
                if (fb) {
                    // Run motion comparison
                    bool motion = motion_detect_check(fb->buf, fb->len);
                    esp_camera_fb_return(fb);

                    // Check debounce and trigger evidence capture
                    if (motion && motion_detect_is_triggered()) {
                        log_i("Motion event — switching to UXGA for evidence capture");

                        // Switch to UXGA JPEG with stabilization
                        sensor_switch_to_uxga(sensor);
                        in_qvga_mode = false;

                        // Capture evidence with empty booking_id (untagged motion capture)
                        // Use epoch time (time() returns seconds since 1970)
                        do_evidence_capture(camera_id, "", (int64_t)time(NULL));

                        // Switch back to QVGA grayscale with stabilization
                        sensor_switch_to_qvga(sensor);
                        in_qvga_mode = true;

                        log_i("Motion evidence captured — resuming QVGA monitoring");
                    }
                } else {
                    log_w("QVGA capture failed — skipping frame");
                }
            }
        }

        delay(1);  // Yield to scheduler (L1: WDT compliance)
    }
}
