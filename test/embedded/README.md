# Hardware Integration Tests — `test/embedded/`

Tests in this directory require a physical ESP32-CAM connected over USB serial.
They are **NOT run in CI** — execute them manually before merging changes that touch hardware abstraction layers (camera driver, SD writer, MQTT transport).

## When to Run

| Change area | Tests to run |
|-------------|-------------|
| `src/camera/camera_driver.*` | `test_camera_init` |
| `src/camera/sd_writer.*` | `test_sd_write` |
| `src/network/mqtt_client.*` | `test_mqtt_connect` |
| `src/core/booking_matcher.*` | `test_mqtt_connect` (T4: roundtrip) |
| New board support | All suites on target board |

## Hardware Setup

### AI-Thinker ESP32-CAM

1. Connect USB-TTL adapter:
   - GND → GND
   - 5V → 5V (power from adapter, **not** 3.3V)
   - TX (adapter) → U0R (GPIO3)
   - RX (adapter) → U0T (GPIO1)

2. Set GPIO0 LOW before reset to enter flash mode:
   - Bridge GPIO0 to GND
   - Press RESET
   - Release RESET (stay bridged for upload)
   - After upload, remove GPIO0 bridge

3. Confirm board shows up:
   ```bash
   ls /dev/cu.usbserial-*    # macOS
   ls /dev/ttyUSB*           # Linux
   ```

### LilyGO T-Camera Plus

Connect via USB-C. No GPIO bridging required — uses auto-reset circuit.

## Running Tests

```bash
# Run all embedded tests (AI-Thinker)
pio test -e esp32cam -f embedded/

# Run a specific suite
pio test -e esp32cam -f embedded/test_camera_init

# Run with verbose output (shows individual test pass/fail)
pio test -e esp32cam -f embedded/test_camera_init -v

# Run on T-Camera Plus
pio test -e tcamera_plus -f embedded/test_camera_init
```

## First-Time Setup for MQTT Tests

The `test_mqtt_connect` suite needs WiFi + broker credentials:

```bash
# 1. Copy the example file
cp test/embedded/test_secrets.h.example test/embedded/test_secrets.h

# 2. Edit with your local values (never commit this file — it's in .gitignore)
nano test/embedded/test_secrets.h

# 3. Start a local broker (if you don't have one running)
brew install mosquitto   # macOS
mosquitto -v             # runs on 0.0.0.0:1883

# 4. Flash and run
pio test -e esp32cam_test -f embedded/test_mqtt_connect
```

For T4 (roundtrip), the device publishes to `limelocker/1/door_event` and receives
its own message back via subscription. No second client needed.

## Test Suites

| Suite | Tests | Last Run | Result | What it validates |
|-------|-------|----------|--------|------------------|
| `test_sd_write` | 6 | 2026-04-15 | ✅ **6/6 PASS** | SD mount, text write/read/verify, 32KB JPEG write, booking_id filename, date dirs, cleanup |
| `test_mqtt_connect` | 5 | 2026-04-15 | ✅ **5/5 PASS** | WiFi connect, MQTT connect, heartbeat publish, door_event roundtrip, socket timeout gate |
| `test_camera_init` | 4 | 2026-04-15 | ✅ **4/4 PASS** | OV2640 init (PID=0x0026), GRAYSCALE QVGA 76800B captured, format/dims validated, deinit clean |
| `test_ntp_sync` | 6 | 2026-04-15 | ✅ **6/6 PASS** | NTP synced 3.5s, epoch plausible, ISO8601 valid, HH-MM-SS valid, epoch_ms confirmed |
| `test_full_flow` | 8 | 2026-04-15 | ✅ **8/8 PASS** | WiFi→MQTT→NTP→door_event→GRAYSCALE capture→SD save→evidence confirm→file verify |
| `test_ota_download` | — | — | TODO | OTA URL validation + partial download (no actual flash) |

> **Full results:** [`_bmad-output/embedded-test-results.md`](../../_bmad-output/embedded-test-results.md)

## Writing New Embedded Tests

```
test/embedded/
└── test_your_feature/
    └── test_main.cpp     # Must define void setup(void) + void loop(void)
```

**Entry point is `setup()` + `loop()`**, not `app_main()` — the `esp32cam_test` environment uses Arduino framework, which requires Arduino-style entry points.

### Template

```cpp
#include <Arduino.h>
#include <unity.h>
#include "esp_log.h"

void setUp(void) {}
void tearDown(void) {}

void test_your_feature_works(void) {
    // ... test body ...
    TEST_ASSERT_TRUE(true);
}

void setup(void) {
    Serial.begin(115200);
    delay(500);
    UNITY_BEGIN();
    RUN_TEST(test_your_feature_works);
    UNITY_END();
}

void loop(void) {}
```

### Useful Macros

| Macro | Use |
|-------|-----|
| `TEST_ASSERT_EQUAL(expected, actual)` | Integer equality |
| `TEST_ASSERT_EQUAL_STRING(exp, act)` | String equality |
| `TEST_ASSERT_NOT_NULL(ptr)` | Pointer not NULL |
| `TEST_ASSERT_GREATER_OR_EQUAL(min, val)` | Minimum value |
| `TEST_ASSERT_EQUAL_HEX8(exp, act)` | Hex byte comparison |
| `TEST_FAIL_MESSAGE("msg")` | Unconditional fail with message |

## Interpreting Serial Output

A passing run looks like:
```
[test_camera_init] STARTING 4 TESTS...
TEST(test_camera_init, test_camera_init_succeeds) PASS
TEST(test_camera_init, test_camera_capture_returns_valid_frame) PASS
TEST(test_camera_init, test_jpeg_header_and_footer_valid) PASS
TEST(test_camera_init, test_camera_deinit_succeeds) PASS
[test_camera_init] 4 tests, 0 failures, 0 ignored
```

A failing run shows:
```
TEST(test_camera_init, test_camera_init_succeeds) FAIL
test/embedded/test_camera_init/test_main.cpp:47: esp_camera_init failed: 0x105
```

Common failures and fixes:

| Error | Likely cause | Fix |
|-------|-------------|-----|
| `esp_camera_init failed: 0x105` | OV2640 ribbon cable unseated / SCCB I2C timeout | Reseat ribbon cable, power-cycle board |
| `returned NULL` on `fb_get` | Camera not initialized | Run `test_camera_init_succeeds` first |
| `frame below 15000 bytes` | Poor lighting / lens cap | Remove lens cap, improve lighting |
| Upload timeout | Wrong port or baud | Check `upload_port` in `platformio.ini` |

## Relationship to Native Tests

Embedded tests and native tests are complementary tiers:

```
                  ┌─────────────────────────────────┐
   test/native/   │ Host-compiled, no hardware       │  Fast (4s), run in CI
                  │ 6 suites, 46 tests               │
                  └─────────────────────────────────┘
                                 ↑
                  mirrors logic from src/ as inline mirrors

                  ┌─────────────────────────────────┐
   test/embedded/ │ On-device, real hardware         │  Manual, pre-merge gate
                  │ test_camera_init + future suites │
                  └─────────────────────────────────┘
                                 ↑
                  exercises actual driver, PSRAM, peripherals
```

The native tests catch algorithmic regressions without hardware. The embedded tests catch hardware integration regressions (PSRAM layout, pin map changes, driver API changes).
