# LimeLocker-Cam: Assembly & Test Guide

## 1. Hardware Supported

| Board | SoC | PSRAM | Flash | SD Mode | Display | Flash LED |
|-------|-----|-------|-------|---------|---------|-----------|
| **LilyGO T-Camera Plus** | ESP32-WROVER-B | 8MB | 4MB | SPI (shared w/ TFT) | ST7789 240x240 | No |
| **AI-Thinker ESP32-CAM** | ESP32-S (WROVER) | 4MB | 4MB | SPI (shared w/ camera!) | No | GPIO 4 |

---

## 2. Bill of Materials

### T-Camera Plus (recommended for dev)

| Item | Qty | Notes |
|------|-----|-------|
| LilyGO T-Camera Plus v1.7 | 1 | ESP32-WROVER-B, OV2640 |
| MicroSD card (FAT32) | 1 | 1-32GB, Class 10 |
| USB cable (micro-USB) | 1 | Data + power |
| USB-Serial adapter (optional) | 1 | If onboard USB fails |

### AI-Thinker ESP32-CAM

| Item | Qty | Notes |
|------|-----|-------|
| AI-Thinker ESP32-CAM | 1 | OV2640 camera module |
| ESP32-CAM-MB (USB adapter) | 1 | For flashing (no onboard USB) |
| MicroSD card (FAT32) | 1 | 1-32GB, Class 10 |
| USB cable (micro-USB) | 1 | For flashing + power |

---

## 3. Development Environment Setup

### Prerequisites

```bash
# Install PlatformIO CLI
pip install platformio

# Install esptool (for partition operations)
pip install esptool

# Clone the repo
cd /Users/geral/bmad6
git clone <repo> limelocker-cam
cd limelocker-cam
```

### Build

```bash
# T-Camera Plus
pio run -e tcamera_plus

# AI-Thinker ESP32-CAM
pio run -e esp32cam
```

### Flash Firmware

```bash
# T-Camera Plus — find the port first
ls /dev/cu.usbserial-*

# Flash (replace port as needed)
pio run -e tcamera_plus -t upload --upload-port /dev/cu.usbserial-XXXXXXXX
```

### Upload LittleFS (config.html for AP mode)

```bash
pio run -e tcamera_plus -t uploadfs --upload-port /dev/cu.usbserial-XXXXXXXX
```

> If LittleFS mount fails with error `-10025`, erase the SPIFFS partition first:
> ```bash
> python3 -m esptool --port /dev/cu.usbserial-XXXXXXXX erase_region 0x3B0000 0x40000
> ```
> Then re-upload LittleFS.

### Serial Monitor

PlatformIO monitor may fail on macOS. Use Python instead:

```python
import serial, time, sys
s = serial.Serial('/dev/cu.usbserial-XXXXXXXX', 115200, timeout=2)
# Reset device:
s.setDTR(False); s.setRTS(True); time.sleep(0.2); s.setRTS(False)
time.sleep(0.5)
while True:
    line = s.readline().decode('utf-8', errors='replace').rstrip()
    if line: print(line)
```

---

## 4. Partition Layout

| Partition | Offset | Size | Purpose |
|-----------|--------|------|---------|
| nvs | 0x9000 | 20KB | WiFi/MQTT credentials |
| otadata | 0xE000 | 8KB | OTA boot metadata |
| app0 | 0x10000 | 1856KB | Firmware slot A |
| app1 | 0x1E0000 | 1856KB | Firmware slot B |
| spiffs | 0x3B0000 | 256KB | LittleFS (config.html) |

---

## 5. First Boot & WiFi Configuration

### Boot Sequence

1. PSRAM check (FATAL if not found)
2. LED status init
3. NVS config read
4. SD card init
5. OTA check (SD firmware.bin)
6. Camera init (UXGA mode, 3 test frames)
7. Camera task on Core 0
8. WiFi connect (or AP mode)
9. NTP, MQTT, heartbeat, booking matcher, upload manager init
10. MJPEG server init (port 80, STA mode only)
11. WDT enabled (15s timeout)

### Entering AP Mode

Three methods:

| Method | How | When |
|--------|-----|------|
| **No credentials** | First boot (NVS empty) | Automatic |
| **SD trigger** | Place empty `APMODE.txt` on SD root | On next boot |
| **WiFi failure** | 5 consecutive failures (~2 min) | Automatic fallback |

### Connecting to AP

1. Look for WiFi network: `LimeCam-CAM-XXXXXX`
   - XXXXXX = last 6 hex chars of MAC address
2. Password: `limecam-xxxxxx` (lowercase MAC)
   - Fallback: `limecam123` (if MAC not yet available)
3. Open browser: `http://192.168.4.1`

### Configuration Form

| Field | Required | Default |
|-------|----------|---------|
| **WiFi SSID** | YES | - |
| **WiFi Password** | YES | - |
| MQTT Broker | No | `mqtt.limelocker.com` |
| MQTT Port | No | `1883` |
| MQTT Username | No | `cam-{mac6}` (auto) |
| MQTT Password | No | `limecam-{mac6}` (auto) |
| Camera ID | No | `CAM-{MAC6}` (auto) |
| Place Slug / Locker ID | No | (set via MQTT later) |

After saving, device reboots and connects to WiFi.

---

## 6. SD Card

### Format

- **FAT32** only
- 1GB to 32GB recommended
- Class 10 or higher

### Directory Structure (auto-created)

```
/capture/YYYY/MM/DD/HH-MM-SS_{camera_id}.jpg           # untagged
/capture/YYYY/MM/DD/HH-MM-SS_{camera_id}_{booking}.jpg  # tagged
/uploaded/...                                            # after upload
/.limecam_id                                             # marker file
```

### Special Files

| File | Purpose |
|------|---------|
| `APMODE.txt` | Force AP mode on boot (empty file) |
| `firmware.bin` | SD OTA: flash on boot, then auto-deleted |
| `firmware.md5` | Optional MD5 hash for SD OTA verification |

### Capacity Management

- Cleanup triggered at 80% full
- Deletes oldest uploaded files first, then oldest untagged captures

---

## 7. MQTT Topics

### Published by Camera

| Topic | QoS | Interval | Content |
|-------|-----|----------|---------|
| `limecam/{id}/heartbeat` | 0 | 30s | Status JSON (18 fields) |
| `limecam/{id}/alert` | 1 | On event | Alert type + details |
| `limecam/{id}/evidence` | 1 | After upload | Evidence metadata |

### Subscribed by Camera

| Topic | QoS | Purpose |
|-------|-----|---------|
| `limecam/{id}/command` | 1 | Remote commands |
| `limelocker/+/door_event` | 0 | Booking events (for photo tagging) |

### Heartbeat JSON

```json
{
  "camera_id": "CAM-F88AF4",
  "status": "ok",
  "uptime_s": 3600,
  "wifi_rssi": -65,
  "sd_free_pct": 75,
  "pending_uploads": 5,
  "boot_count": 1,
  "brownout_count": 0,
  "wdt_reboot_count": 0,
  "uxga_fail_count": 0,
  "ntp_synced": true,
  "ntp_offset_ms": 120,
  "firmware_version": "1.0.0",
  "free_heap": 140000,
  "free_psram": 4000000,
  "untagged_today": 2
}
```

### Remote Commands

```bash
# Restart
mosquitto_pub -h mqtt.limelocker.com -t "limecam/CAM-F88AF4/command" \
  -m '{"action":"restart"}'

# Configure locker/place
mosquitto_pub -h mqtt.limelocker.com -t "limecam/CAM-F88AF4/command" \
  -m '{"action":"configure","locker_id":"shopping-morumbi"}'

# OTA update
mosquitto_pub -h mqtt.limelocker.com -t "limecam/CAM-F88AF4/command" \
  -m '{"action":"ota","firmware_url":"https://...supabase.co/storage/v1/object/public/firmware/limecam/firmware-1.1.0.bin","md5":"abc123..."}'
```

---

## 8. EMQX Setup (MQTT Broker)

### Auto-provisioning

Camera connects with MAC-derived credentials:
- User: `cam-{mac6_lowercase}` (e.g., `cam-f88af4`)
- Pass: `limecam-{mac6_lowercase}` (e.g., `limecam-f88af4`)

### Manual provisioning (EMQX dashboard)

```bash
# Create MQTT user for camera
EMQX_URL="http://174.138.54.18:18083"
TOKEN=$(curl -sf "$EMQX_URL/api/v5/login" \
    -X POST -H "Content-Type: application/json" \
    -d '{"username":"admin","password":"LimeEmqx2026!"}' \
    | python3 -c "import sys,json; print(json.load(sys.stdin)['token'])")

PASSWORD=$(python3 -c "import secrets,string; print(''.join(secrets.choice(string.ascii_letters+string.digits) for _ in range(32)))")

curl -sf "$EMQX_URL/api/v5/authentication/password_based:built_in_database/users" \
    -X POST -H "Content-Type: application/json" \
    -H "Authorization: Bearer $TOKEN" \
    -d "{\"user_id\":\"cam-f88af4\",\"password\":\"$PASSWORD\",\"is_superuser\":false}"

echo "MQTT User: cam-f88af4"
echo "MQTT Pass: $PASSWORD"
```

---

## 9. Test Checklist

### 9.1 Hardware Verification

| # | Test | Expected | Pass |
|---|------|----------|------|
| 1 | Power on via USB | Serial output at 115200 baud | [ ] |
| 2 | PSRAM detected | `PSRAM found: XXXXXX bytes free` | [ ] |
| 3 | Camera init | `Camera init OK - UXGA mode, 3 frames discarded` | [ ] |
| 4 | SD card mount | `SD SPI mounted: XXXmb total` | [ ] |
| 5 | SD health check | `SD health check passed` | [ ] |

### 9.2 WiFi & AP Mode

| # | Test | Expected | Pass |
|---|------|----------|------|
| 6 | AP mode (first boot) | SSID `LimeCam-CAM-XXXXXX` visible | [ ] |
| 7 | Connect to AP | Password `limecam-xxxxxx` accepted | [ ] |
| 8 | Config page loads | `http://192.168.4.1` shows form | [ ] |
| 9 | Save WiFi only | Reboots, connects to WiFi | [ ] |
| 10 | WiFi connected | `WiFi connected! IP: X.X.X.X` in serial | [ ] |
| 11 | APMODE.txt trigger | Place file on SD, reboot -> AP mode | [ ] |
| 12 | WiFi fallback | Wrong SSID -> 5 failures -> AP mode (~2 min) | [ ] |

### 9.3 NTP & Time

| # | Test | Expected | Pass |
|---|------|----------|------|
| 13 | NTP sync | `NTP synced` in serial | [ ] |
| 14 | Timestamp in filenames | `/capture/YYYY/MM/DD/HH-MM-SS_...` | [ ] |

### 9.4 MQTT

| # | Test | Expected | Pass |
|---|------|----------|------|
| 15 | MQTT connect | `MQTT connected to mqtt.limelocker.com` | [ ] |
| 16 | Heartbeat published | Every 30s on `limecam/{id}/heartbeat` | [ ] |
| 17 | Subscribe commands | `Subscribed: limecam/{id}/command` | [ ] |
| 18 | Restart command | Send `{"action":"restart"}` -> reboots | [ ] |
| 19 | Configure command | Send `{"action":"configure","locker_id":"test"}` -> saved | [ ] |

### 9.5 Evidence Capture

| # | Test | Expected | Pass |
|---|------|----------|------|
| 20 | Motion detection | Move in front of camera -> `MOTION detected` | [ ] |
| 21 | Photo saved to SD | JPEG in `/capture/YYYY/MM/DD/` | [ ] |
| 22 | JPEG valid | File > 15KB, opens correctly | [ ] |
| 23 | EXIF metadata | DateTime, Make, Model tags present | [ ] |

### 9.6 Booking Matcher

| # | Test | Expected | Pass |
|---|------|----------|------|
| 24 | Door event received | Publish to `limelocker/+/door_event` | [ ] |
| 25 | Photo tagged | Filename includes booking_id | [ ] |
| 26 | Upload triggered | Tagged photo queued for Supabase upload | [ ] |

### 9.7 Upload Manager

| # | Test | Expected | Pass |
|---|------|----------|------|
| 27 | Upload to Supabase | HTTPS PUT to Supabase Storage | [ ] |
| 28 | File moved | After upload: `/capture/` -> `/uploaded/` | [ ] |
| 29 | Retry on failure | Network drop -> retry with backoff | [ ] |

### 9.8 MJPEG Live View

| # | Test | Expected | Pass |
|---|------|----------|------|
| 30 | Stream URL | `http://{camera_ip}/stream` in browser | [ ] |
| 31 | Live video | ~5fps MJPEG stream visible | [ ] |
| 32 | Single client | Second client gets 503 | [ ] |

### 9.9 OTA Updates

| # | Test | Expected | Pass |
|---|------|----------|------|
| 33 | SD OTA | Place `firmware.bin` on SD -> flash on boot | [ ] |
| 34 | MQTT OTA | Send OTA command -> downloads + flashes | [ ] |
| 35 | Rollback | 3 failed boots -> auto-rollback to previous | [ ] |
| 36 | MD5 verification | Wrong MD5 -> OTA rejected | [ ] |

### 9.10 Resilience

| # | Test | Expected | Pass |
|---|------|----------|------|
| 37 | No SD boot | `SD init failed - continuing without SD` | [ ] |
| 38 | WiFi drop | Reconnects automatically | [ ] |
| 39 | MQTT drop | Reconnects with backoff | [ ] |
| 40 | WDT active | Loop heartbeat every 5s in serial | [ ] |
| 41 | Boot recovery alert | After reboot: `BOOT_RECOVERY` alert | [ ] |

---

## 10. Troubleshooting

| Problem | Cause | Fix |
|---------|-------|-----|
| `FATAL: PSRAM not found` | Wrong board or bad connection | Check board has PSRAM, verify build env |
| `Camera init failed` | PSRAM fragmented or wrong pins | Ensure camera inits BEFORE WiFi |
| `SD init failed` | Wrong SPI pins or bad card | Try different card, check FAT32 format |
| `LittleFS mount failed -10025` | Stale SPIFFS partition | `esptool erase_region 0x3B0000 0x40000` |
| `192.168.4.1 not loading` | MJPEG server holding port 80 | Fixed in firmware — MJPEG stops on AP fallback |
| `WiFi NO_AP_FOUND (201)` | SSID case mismatch or out of range | Check exact SSID name, move closer |
| `MQTT connect failed` | Wrong broker/credentials | Verify NVS config via serial, check EMQX user |
| `WDT timeout` | Blocking operation in loop | Check MQTT socket timeout = 5s |
| Serial monitor garbled | Wrong baud rate | Use 115200 |

---

## 11. OTA Deploy Script

For fleet firmware updates:

```bash
# Upload firmware to Supabase + send OTA to cameras
./scripts/ota-deploy-cam.sh \
  --file .pio/build/tcamera_plus/firmware.bin \
  --version 1.1.0 \
  --percent 10        # 10% staged rollout
  --dry-run           # preview only
```

---

## 12. Quick Reference

```
AP SSID:    LimeCam-{camera_id}
AP Pass:    limecam-{mac6_lower}
Config URL: http://192.168.4.1
MQTT:       limecam/{camera_id}/heartbeat (every 30s)
Stream:     http://{ip}/stream (STA mode, 5fps)
SD Trigger: APMODE.txt on SD root -> force AP mode
SD OTA:     firmware.bin on SD root -> flash on boot
Serial:     115200 baud
WDT:        15 seconds
```
