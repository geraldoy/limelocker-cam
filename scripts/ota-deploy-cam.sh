#!/bin/bash
# ota-deploy-cam.sh — Upload LimeLocker-Cam firmware to Supabase and trigger OTA
# Adapted from LimeLocker2 scripts/ota-deploy.sh (L3)
#
# Usage:
#   ./scripts/ota-deploy-cam.sh --file .pio/build/esp32cam/firmware.bin --version 1.1.0
#   ./scripts/ota-deploy-cam.sh --file firmware.bin --version 1.1.0 --percent 10
#   ./scripts/ota-deploy-cam.sh --file firmware.bin --version 1.1.0 --percent 10 --dry-run

set -euo pipefail

# Configuration (override via environment variables)
SUPABASE_URL="${SUPABASE_URL:-https://YOUR-PROJECT.supabase.co}"
SUPABASE_KEY="${SUPABASE_SERVICE_ROLE_KEY:-}"
MQTT_BROKER="${MQTT_BROKER:-}"
MQTT_PORT="${MQTT_PORT:-1883}"
MQTT_USER="${MQTT_USER:-}"
MQTT_PASS="${MQTT_PASS:-}"
BUCKET="firmware"
PREFIX="limecam"

# Defaults
VERSION=""
FILE=""
PERCENT=100
DRY_RUN=false

# Parse arguments
while [[ $# -gt 0 ]]; do
  case "$1" in
    --file)     FILE="$2"; shift 2 ;;
    --version)  VERSION="$2"; shift 2 ;;
    --percent)  PERCENT="$2"; shift 2 ;;
    --dry-run)  DRY_RUN=true; shift ;;
    --help)
      echo "Usage: $0 --file <firmware.bin> --version <semver> [--percent N] [--dry-run]"
      echo ""
      echo "Options:"
      echo "  --file      Path to firmware binary (required)"
      echo "  --version   Semantic version string, e.g., 1.1.0 (required)"
      echo "  --percent   Percentage of fleet to update (default: 100)"
      echo "  --dry-run   Preview without sending OTA commands"
      exit 0
      ;;
    *) echo "Unknown option: $1"; exit 1 ;;
  esac
done

# Validate required args
if [[ -z "$FILE" ]]; then echo "Error: --file is required"; exit 1; fi
if [[ -z "$VERSION" ]]; then echo "Error: --version is required"; exit 1; fi
if [[ ! -f "$FILE" ]]; then echo "Error: file not found: $FILE"; exit 1; fi
if [[ -z "$SUPABASE_KEY" ]]; then echo "Error: SUPABASE_SERVICE_ROLE_KEY not set"; exit 1; fi

# Calculate MD5
if command -v md5sum &>/dev/null; then
  MD5=$(md5sum "$FILE" | awk '{print $1}')
elif command -v md5 &>/dev/null; then
  MD5=$(md5 -q "$FILE")
else
  echo "Error: md5sum or md5 not found"; exit 1
fi

FILE_SIZE=$(stat -f%z "$FILE" 2>/dev/null || stat -c%s "$FILE" 2>/dev/null)

echo "=== LimeLocker-Cam OTA Deploy ==="
echo "File:    $FILE ($FILE_SIZE bytes)"
echo "Version: $VERSION"
echo "MD5:     $MD5"
echo "Percent: $PERCENT%"
echo "Dry run: $DRY_RUN"
echo ""

# Upload firmware to Supabase Storage
UPLOAD_PATH="${PREFIX}/firmware-${VERSION}.bin"
FIRMWARE_URL="${SUPABASE_URL}/storage/v1/object/public/${BUCKET}/${UPLOAD_PATH}"

if [[ "$DRY_RUN" == "false" ]]; then
  echo "Uploading firmware to ${BUCKET}/${UPLOAD_PATH}..."
  curl -s -X POST "${SUPABASE_URL}/storage/v1/object/${BUCKET}/${UPLOAD_PATH}" \
    -H "Authorization: Bearer ${SUPABASE_KEY}" \
    -H "Content-Type: application/octet-stream" \
    -H "x-upsert: true" \
    --data-binary "@${FILE}" | jq .

  echo "Uploading MD5..."
  echo "$MD5" | curl -s -X POST "${SUPABASE_URL}/storage/v1/object/${BUCKET}/${PREFIX}/firmware-${VERSION}.md5" \
    -H "Authorization: Bearer ${SUPABASE_KEY}" \
    -H "Content-Type: text/plain" \
    -H "x-upsert: true" \
    --data-binary @- | jq .

  echo "Firmware URL: $FIRMWARE_URL"
  echo ""
else
  echo "[DRY RUN] Would upload to: ${BUCKET}/${UPLOAD_PATH}"
  echo "[DRY RUN] Firmware URL would be: $FIRMWARE_URL"
  echo ""
fi

# Query active cameras
echo "Querying active cameras..."
CAMERAS=$(curl -s "${SUPABASE_URL}/rest/v1/cameras?select=camera_id&status=eq.active" \
  -H "Authorization: Bearer ${SUPABASE_KEY}" \
  -H "apikey: ${SUPABASE_KEY}" | jq -r '.[].camera_id')

TOTAL=$(echo "$CAMERAS" | grep -c . || echo "0")
echo "Active cameras: $TOTAL"

if [[ "$TOTAL" -eq 0 ]]; then
  echo "No active cameras found. Firmware uploaded but no OTA commands sent."
  exit 0
fi

# Select cameras for staged rollout
if [[ "$PERCENT" -lt 100 ]]; then
  SELECT=$(( (TOTAL * PERCENT + 99) / 100 ))  # Round up
  SELECTED=$(echo "$CAMERAS" | shuf -n "$SELECT")
  echo "Staged rollout: $SELECT of $TOTAL cameras ($PERCENT%)"
else
  SELECTED="$CAMERAS"
  echo "Full rollout: all $TOTAL cameras"
fi

# Build MQTT OTA command
PAYLOAD="{\"action\":\"ota\",\"firmware_url\":\"${FIRMWARE_URL}\",\"md5\":\"${MD5}\"}"
SENT=0

echo ""
echo "Sending OTA commands..."

for cam in $SELECTED; do
  if [[ "$DRY_RUN" == "true" ]]; then
    echo "  [DRY RUN] $cam"
  else
    if [[ -n "$MQTT_BROKER" ]]; then
      mosquitto_pub -h "$MQTT_BROKER" -p "$MQTT_PORT" \
        ${MQTT_USER:+-u "$MQTT_USER"} ${MQTT_PASS:+-P "$MQTT_PASS"} \
        -t "limecam/${cam}/command" -m "$PAYLOAD" -q 1 2>/dev/null && \
        echo "  OK: $cam" || echo "  FAIL: $cam"
    else
      echo "  SKIP: $cam (MQTT_BROKER not configured)"
    fi
  fi
  SENT=$((SENT + 1))
done

echo ""
echo "=== Summary ==="
echo "Firmware: v${VERSION} (${FILE_SIZE} bytes, MD5: ${MD5})"
echo "Cameras:  ${SENT} / ${TOTAL} targeted"
echo "URL:      ${FIRMWARE_URL}"
echo "Done."
