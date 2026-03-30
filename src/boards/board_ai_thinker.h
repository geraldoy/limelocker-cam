#pragma once
// ============================================================
// TTGO T-Camera Board Definition
// ESP32-S (WROVER), 4MB PSRAM, 4MB Flash
// SD: SPI mode (shared bus with camera data pins!)
// LED: Built-in white flash LED on GPIO 4
// ============================================================

#define BOARD_NAME              "TTGO T-Camera"

// --- Board feature flags ---
#define HAS_LED_FLASH           1       // GPIO 4 flash LED
#define HAS_SD_MMC              0       // No SD_MMC
#define HAS_SD_SPI              1       // SPI SD
#define HAS_TFT_DISPLAY         0       // No display
#define HAS_OLED_DISPLAY        0       // No OLED
#define HAS_PIR_SENSOR          0       // No PIR
#define HAS_BUTTON              0       // No button
#define HAS_BATTERY_MGMT        0       // No IP5306
#define HAS_MICROPHONE          0       // No I2S mic

// --- Flash LED ---
#define PIN_FLASH_LED           4

// --- Status LED ---
// No dedicated status LED on TTGO T-Camera
#define HAS_STATUS_LED          0

// --- SD Card (SPI mode) ---
// Shared SPI pins: MOSI=19, MISO=22, SCLK=21
// WARNING: These conflict with camera Y2 (17), VSYNC (22), PCLK (21)!
// SD access requires camera to be idle or use careful timing (E6)
#define PIN_SD_CS               0
#define PIN_SD_MOSI             19
#define PIN_SD_MISO             22
#define PIN_SD_CLK              21

// SPI aliases for sd_writer.cpp
#define SPI_SCLK   PIN_SD_CLK
#define SPI_MISO   PIN_SD_MISO
#define SPI_MOSI   PIN_SD_MOSI

// --- OV2640 Camera Pins (TTGO T-Camera) ---
#define PWDN_GPIO_NUM           32
#define RESET_GPIO_NUM          -1
#define XCLK_GPIO_NUM           27
#define SIOD_GPIO_NUM           25      // SDA SCCB
#define SIOC_GPIO_NUM           23      // SCL SCCB
#define Y9_GPIO_NUM             19
#define Y8_GPIO_NUM             36
#define Y7_GPIO_NUM             18
#define Y6_GPIO_NUM             39
#define Y5_GPIO_NUM             5
#define Y4_GPIO_NUM             34
#define Y3_GPIO_NUM             35
#define Y2_GPIO_NUM             17
#define VSYNC_GPIO_NUM          22
#define HREF_GPIO_NUM           26
#define PCLK_GPIO_NUM           21
