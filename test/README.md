# LimeLocker-Cam — Test Suite

## Overview

Two-tier test architecture for the ESP32-CAM evidence-capture firmware.

```
test/
├── native/                 # Host-compiled, no hardware — runs in CI
│   ├── test_config.h       # Shared constants (timestamps, thresholds, URLs)
│   ├── mocks/              # Arduino / ESP32 API stubs for macOS/Linux
│   ├── helpers/            # Shared assertion helpers (test_utils.h)
│   ├── fixtures/           # Test data builders (booking_fixtures, jpeg_fixtures)
│   ├── test_jpeg_validation/
│   ├── test_filename_gen/
│   ├── test_booking_matcher/
│   ├── test_wifi_backoff/
│   ├── test_ota_whitelist/
│   └── test_heartbeat_json/
└── embedded/               # On-device, physical hardware — NOT in CI
    ├── README.md           # Hardware setup and run instructions
    └── test_camera_init/   # OV2640 init + first-frame JPEG validation
```

---

## Quick Start

```bash
# Run all 46 native tests (fast — ~4s, no hardware)
pio test -e native_test

# Run a specific native suite
pio test -e native_test -f native/test_booking_matcher

# Run embedded camera test (requires AI-Thinker ESP32-CAM over USB)
pio test -e esp32cam_test -f embedded/test_camera_init

# Verbose output (shows each test name)
pio test -e native_test -v

# Debug output (full compiler and test runner output)
pio test -e native_test -vvv
```

---

## Native Test Suites (CI Gate)

All 6 suites run in ~4 seconds on macOS/Linux. No physical hardware required.

| Suite | Tests | Risk | What it covers |
|-------|-------|------|----------------|
| `test_jpeg_validation` | 9 | R1-001 (Score 9) | JPEG corruption detection: size, header, footer, fallback |
| `test_filename_gen` | 7 | R1-003 | SD filename format, idempotency, booking_id embedding |
| `test_booking_matcher` | 8 | R3-001, R3-005 | ±30s/±60s window match, ring buffer overflow, duplicates |
| `test_wifi_backoff` | 8 | R2-001 (Score 9) | Exponential backoff cap, MQTT socket timeout gate |
| `test_ota_whitelist` | 8 | R5-002 (Score 6) | OTA URL security: domain, scheme, path traversal |
| `test_heartbeat_json` | 6 | R2-003 | 16-field JSON contract, types, semver format |
| **Total** | **46** | | |

---

## Test Infrastructure

### Shared Constants — `test/native/test_config.h`

Canonical values that must stay in sync with production `src/config.h`:

```cpp
#include "test_config.h"

TEST_BASE_TS               // 2026-04-15 12:00:00 UTC anchor
TEST_BOOKING_RING_SIZE     // 100
TEST_JPEG_MIN_SIZE_BYTES   // 15000
TEST_MQTT_SOCKET_TIMEOUT_S // 5  ← R2-001 gate; must stay ≤5
TEST_OTA_VALID_HOST        // "ucnofbrxoeuvnxajpfan.supabase.co"
```

**When to update:** Any time the corresponding constant in `src/config.h` changes, update `test_config.h` and verify all affected test suites still compile and pass.

### Shared Assertion Helpers — `test/native/helpers/test_utils.h`

Wrappers around Unity macros for domain-specific assertions:

| Helper | What it checks |
|--------|---------------|
| `assert_string_contains(haystack, needle, label)` | Substring presence |
| `assert_string_not_contains(...)` | Substring absence |
| `assert_string_prefix(str, prefix, label)` | String starts with prefix |
| `assert_string_suffix(str, suffix, label)` | String ends with suffix |
| `assert_valid_semver(ver, label)` | MAJOR.MINOR.PATCH format |
| `assert_json_has_field(json, field, label)` | JSON key presence |
| `json_count_fields(json)` | Count top-level JSON keys |
| `assert_jpeg_header(buf, len, label)` | 0xFF 0xD8 at start |
| `assert_jpeg_footer(buf, len, label)` | 0xFF 0xD9 at end |

### Mock Headers — `test/native/mocks/`

Minimal stubs enabling firmware C++ to compile on macOS/Linux:

| File | Stubs provided |
|------|---------------|
| `Arduino.h` | `millis()`, `delay()`, `HIGH/LOW`, `log_i/w/e/d`, `String` |
| `freertos_mock.h` | `QueueHandle_t`, `xQueueCreate/Send/Receive` (no-ops) |
| `esp_camera_mock.h` | Full `esp_camera.h` API with configurable mock state |

**Using `esp_camera_mock.h` in a new native test:**
```cpp
#include "esp_camera_mock.h"

void setUp(void) { esp_camera_mock_reset(); }

void test_my_logic(void) {
    g_mock_frame_len = 32000;           // valid frame
    g_mock_capture_fail_n = 2;          // first 2 captures return NULL
    // ... exercise code under test ...
}
```

### Data Fixtures — `test/native/fixtures/`

Test data builders (analogous to factories in web test frameworks):

**`booking_fixtures.h`** — booking event builders:
```cpp
#include "../fixtures/booking_fixtures.h"

booking_event_t bk = make_booking_active_at(BASE_TS, "BKG-001");
booking_event_t past = make_booking_past(BASE_TS, 45, "BKG-002");
booking_event_t future = make_booking_future(BASE_TS, 120, "BKG-003");
```

**`jpeg_fixtures.h`** — JPEG test data:
```cpp
#include "../fixtures/jpeg_fixtures.h"

uint8_t* buf = jpeg_alloc_valid(JPEG_SIZE_VALID);
// ... test ...
free(buf);

capture_result_t cap = make_capture_corrupt_size(BASE_TS);
// ... test ...
free(cap.buf);
```

---

## Test Patterns

### Given-When-Then structure

All tests in this project follow the GWT narrative in their docblock:
```cpp
/**
 * GIVEN booking from BASE_TS to BASE_TS+60
 * WHEN photo captured at BASE_TS+25 (within ±30s)
 * THEN match found — idx >= 0
 */
void test_booking_match_within_30s_window(void) { ... }
```

### Logic mirroring (not linking)

Native tests mirror logic from `src/` inline rather than linking to hardware-dependent implementation files. This avoids pulling in `<esp_camera.h>`, FreeRTOS, etc.

**Trade-off:** If production logic changes, the mirror in the test must be updated.

**Convention:** Each mirrored function has a comment `// mirrors src/<file>:<line>` pointing to the authoritative implementation.

### setUp / tearDown

Always reset global state in `setUp()` so tests are independent:
```cpp
void setUp(void) {
    memset(s_ring, 0, sizeof(s_ring));
    s_ring_count = 0;
    s_ring_head  = 0;
}
void tearDown(void) {}
```

### No hard-coded waits

Tests contain no `delay()`, `vTaskDelay()`, or `sleep()` calls. All logic is deterministic (no I/O, no timing). This is why burn-in (10× repetition) is meaningful: any single failure in burn-in is a bug, not flakiness.

---

## Adding New Native Tests

1. Create directory: `test/native/test_your_feature/`
2. Create `test_main.cpp` with `int main()` (native platform uses `main`, not `app_main`)
3. Include `<unity.h>` and `../test_config.h` (for shared constants)
4. Include `../helpers/test_utils.h` (for shared assertions)
5. PlatformIO auto-discovers via `test_filter = native/*` in `platformio.ini`

**Template:**
```cpp
#include <unity.h>
#include "../test_config.h"
#include "../helpers/test_utils.h"

void setUp(void) {}
void tearDown(void) {}

/**
 * GIVEN <precondition>
 * WHEN <action>
 * THEN <expected outcome>
 */
void test_your_feature_scenario(void) {
    // Arrange
    // Act
    // Assert
    TEST_ASSERT_TRUE(true);
}

int main(int argc, char** argv) {
    UNITY_BEGIN();
    RUN_TEST(test_your_feature_scenario);
    return UNITY_END();
}
```

---

## Adding New Embedded Tests

See [test/embedded/README.md](embedded/README.md) for hardware setup and patterns.

---

## CI Integration

| Stage | Command | When | Blocks merge? |
|-------|---------|------|---------------|
| Native tests | `pio test -e native_test` | All pushes | Yes |
| Burn-in (10×) | `pio test -e native_test` ×10 | PRs to main only | Yes |
| Embedded tests | Manual | Before hardware PRs | No (manual gate) |

See [docs/ci.md](../docs/ci.md) for the full pipeline guide.

Run the full CI pipeline locally:
```bash
./scripts/ci-local.sh            # build + tests + burn-in 3×
./scripts/ci-local.sh --skip-build  # tests only (no firmware compile)
./scripts/burn-in.sh             # standalone 10× burn-in
```

---

## Risk → Test Traceability

| Risk ID | Score | Description | Covered by |
|---------|-------|-------------|-----------|
| R1-001 | 9 | JPEG corruption embeds corrupt evidence | `test_jpeg_validation` |
| R1-002 | 9 | PSRAM alloc order crashes firmware | `test/embedded/test_camera_init` |
| R2-001 | 9 | MQTT socket timeout causes WDT crash | `test_wifi_backoff` (MQTT_SOCKET_TIMEOUT gate) |
| R3-001 | 6 | False match embeds wrong booking_id | `test_booking_matcher` |
| R3-003 | 6 | TLS heap exhaustion on upload | Not yet covered (P1 — future suite) |
| R3-005 | 6 | Ring buffer overflow drops bookings silently | `test_booking_matcher` |
| R5-002 | 6 | Malicious OTA URL exploits device | `test_ota_whitelist` |

---

## Troubleshooting

**`0 test cases: 0 succeeded` — all suites SKIPPED**
- Check `test_filter` in `platformio.ini` matches the actual directory structure
- Run `pio test -e native_test -vvv` and look for "Test discovery" output

**`use of undeclared identifier 'snprintf'`**
- Add `#include <cstdio>` and `using std::snprintf;` at the top of the file

**`undefined reference to 'millis'`**
- Add `-I test/native/mocks` to `build_flags` in `[env:native_test]`

**`error: unknown type name 'String'`**
- Same fix as above — `Arduino.h` mock defines `String`

**Test passes locally but FAILS in burn-in CI**
- Look for uninitialized variables or state leaking between `setUp()` calls
- Run: `pio test -e native_test -vvv` locally 10× to reproduce
