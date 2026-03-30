#pragma once
// ============================================================
// LilyGO T-Camera Plus Board Definition
// ESP32-WROVER-B, 8MB PSRAM, 4MB Flash
// SD: SPI mode (shares HSPI bus with TFT display)
// TFT: ST7789 240x240 on shared SPI bus
// No LED flash — relies on ambient light
// IP5306 battery management
// ============================================================

#define BOARD_NAME              "LilyGO T-Camera Plus"

// --- Board feature flags ---
#define HAS_LED_FLASH           0       // No flash LED
#define HAS_STATUS_LED          0       // No status LED (use TFT instead)
#define HAS_SD_MMC              0       // No SD_MMC
#define HAS_SD_SPI              1       // SD via SPI (shared bus with TFT)
#define HAS_TFT_DISPLAY         1       // ST7789 240x240
#define HAS_OLED_DISPLAY        0       // No OLED
#define HAS_PIR_SENSOR          0       // No PIR on Plus variant
#define HAS_BUTTON              0       // No button
#define HAS_BATTERY_MGMT        1       // IP5306 at I2C 0x75
#define HAS_MICROPHONE          1       // I2S mic

// --- Shared SPI Bus (HSPI_HOST) ---
// TFT and SD card share this bus, differentiated by CS pin
#define SPI_MISO                22
#define SPI_MOSI                19
#define SPI_SCLK                21

// --- SD Card (SPI mode, shared bus) ---
#define PIN_SD_CS               0
#define SD_SPI_MISO             SPI_MISO
#define SD_SPI_MOSI             SPI_MOSI
#define SD_SPI_CLK              SPI_SCLK

// --- TFT Display (ST7789 240x240) ---
#define TFT_CS                  12
#define TFT_DC                  15
#define TFT_BK                  2       // Backlight (HIGH = on)
#define TFT_WIDTH               240
#define TFT_HEIGHT              240
#define TFT_SPI_FREQ            26000000  // 26 MHz

// --- I2C Bus (shared: camera SCCB + IP5306 + BME280) ---
#define I2C_SDA                 18
#define I2C_SCL                 23

// --- IP5306 Power Management ---
#define IP5306_ADDR             0x75
#define IP5306_REG_SYS_CTL0    0x00
#define IP5306_BOOST_ON         0x37
#define IP5306_BOOST_OFF        0x35

// --- I2S Microphone ---
#define I2S_SCK                 14
#define I2S_WS                  32
#define I2S_DOUT                33

// --- OV2640 Camera Pins ---
// NOTE: GPIO 13 is a JTAG pin — needs pullup config before camera init
// Pinout from TTGO-Camera Plus box documentation (remapped for esp_camera driver)
// The driver expects Y2-Y9, so we shift the physical Y0-Y7 pins
#define PWDN_GPIO_NUM           -1      // Not connected
#define RESET_GPIO_NUM          -1      // Not connected
#define XCLK_GPIO_NUM           4
#define SIOD_GPIO_NUM           18      // Shared with I2C_SDA
#define SIOC_GPIO_NUM           23      // Shared with I2C_SCL
#define Y9_GPIO_NUM             34      // Physical Y0 -> Driver Y9 (D7)
#define Y8_GPIO_NUM             13      // Physical Y1 -> Driver Y8 (D6) [JTAG pin!]
#define Y7_GPIO_NUM             26      // Physical Y2 -> Driver Y7 (D5)
#define Y6_GPIO_NUM             35      // Physical Y3 -> Driver Y6 (D4)
#define Y5_GPIO_NUM             39      // Physical Y4 -> Driver Y5 (D3)
#define Y4_GPIO_NUM             38      // Physical Y5 -> Driver Y4 (D2)
#define Y3_GPIO_NUM             37      // Physical Y6 -> Driver Y3 (D1)
#define Y2_GPIO_NUM             36      // Physical Y7 -> Driver Y2 (D0)
#define VSYNC_GPIO_NUM          5
#define HREF_GPIO_NUM           27
#define PCLK_GPIO_NUM           25

// --- Board-specific init quirks ---
// 1. Call gpio_pullup_en(GPIO_NUM_13) before esp_camera_init() (JTAG pin)
// 2. Call setPowerBoostKeepOn() via IP5306 I2C to prevent auto-shutdown
// 3. TFT display needs invertDisplay(true) for correct colors
// 4. SPI bus initialized by TFT driver — SD must init after TFT or use same bus handle
