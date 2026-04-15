# LimeLocker-Cam — CI Pipeline Guide

## Overview

GitHub Actions pipeline with 4 jobs. Total time: **< 10 minutes**.

```
push/PR → build-check (parallel) → native-tests → burn-in (PRs to main only)
                    ↘ static-analysis (non-blocking, parallel)
```

## Pipeline Jobs

| Job | Trigger | Duration | Blocks merge? |
|-----|---------|----------|---------------|
| `build-check` (esp32cam) | all pushes | ~3 min | Yes |
| `build-check` (tcamera_plus) | all pushes | ~3 min | Yes |
| `native-tests` | after build | ~1 min | Yes |
| `burn-in` | PR to main only | ~5 min | Yes |
| `static-analysis` | all pushes | ~2 min | No (non-blocking) |

## Running Locally

```bash
# Full CI mirror (build + test + burn-in 3×)
./scripts/ci-local.sh

# Skip firmware build (tests only)
./scripts/ci-local.sh --skip-build

# Custom burn-in iterations
./scripts/ci-local.sh --burn-in=10

# Just the native tests
pio test -e native_test

# Standalone burn-in (10 iterations, same as CI)
./scripts/burn-in.sh

# Specific test suite
pio test -e native_test -f native/test_booking_matcher
```

## Test Suites

All 6 suites in `test/native/` — run in ~4 seconds total, no hardware required:

| Suite | Tests | What it covers |
|-------|-------|----------------|
| `test_jpeg_validation` | 9 | JPEG corruption detection (R1-001, score 9) |
| `test_filename_gen` | 7 | SD filename format + idempotency |
| `test_booking_matcher` | 8 | Time-window matching, ring buffer overflow |
| `test_wifi_backoff` | 8 | Exponential backoff + MQTT timeout guard |
| `test_ota_whitelist` | 8 | OTA URL security (R5-002, score 6) |
| `test_heartbeat_json` | 6 | 18-field JSON schema contract |
| **Total** | **46** | |

## Secrets Required

No secrets needed for the current pipeline. If you add Slack notifications:

| Secret | Where | Purpose |
|--------|-------|---------|
| `SLACK_WEBHOOK` | Repo Settings → Secrets | Failure notifications |

## Adding a GitHub Remote

```bash
cd /Users/geral/bmad6/limelocker-cam
git remote add origin https://github.com/YOUR-ORG/limelocker-cam.git
git push -u origin main
```

The CI pipeline activates automatically on first push.

## Firmware Build Environments

| Env | Board | Notes |
|-----|-------|-------|
| `esp32cam` | AI-Thinker ESP32-CAM | 4MB flash, SD_MMC |
| `tcamera_plus` | LilyGO T-Camera Plus | 8MB PSRAM, SPI SD |
| `native_test` | Host (macOS/Linux) | No hardware, CI fast path |

## Debugging Failed CI Runs

1. Check the **Firmware Size Report** in the job summary — sudden bloat = likely regression
2. For native test failures: run `pio test -e native_test -vvv` locally for full output
3. For build failures: run `pio run -e esp32cam -v` locally
4. cppcheck report is uploaded as an artifact on every run

## Adding New Native Tests

```
test/native/
└── test_your_feature/
    └── test_main.cpp   # Must have int main() with UNITY_BEGIN/END
```

PlatformIO auto-discovers via `test_filter = native/*` in `platformio.ini`.

## Adding Hardware Integration Tests

Hardware tests go in `test/embedded/` — they require a physical ESP32-CAM and are NOT run in CI. Run manually:

```bash
pio test -e esp32cam -f embedded/test_camera_init
```
