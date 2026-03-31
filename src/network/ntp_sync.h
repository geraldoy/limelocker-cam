#pragma once
#include <Arduino.h>

// NTP constants
#define NTP_SERVER              "pool.ntp.org"
#define NTP_SYNC_INTERVAL_MS    3600000   // 1 hour resync (E7: non-negotiable)
#define NTP_TIMEOUT_MS          10000     // 10s timeout for initial sync

// Initialize SNTP: configTime() with pool.ntp.org
// Call after WiFi connects
bool ntp_sync_init();

// Non-blocking sync loop: initial sync poll + 1-hour resync
// Call from Core 1 loop()
void ntp_sync_loop();

// Status getters for heartbeat (Story 2.2)
bool ntp_is_synced();
int32_t ntp_get_offset_ms();

// Corrected epoch time in milliseconds (RTC + NTP offset)
int64_t ntp_get_epoch_ms();

// Timestamp formatting utilities
// Writes ISO 8601 string to buf: "2026-03-29T14:32:15Z"
void ntp_format_iso8601(char* buf, size_t buf_size);

// Writes HH-MM-SS string to buf for SD card filenames
void ntp_format_hhmmss(char* buf, size_t buf_size);

// Cross-core globals (32-bit reads are atomic on ESP32)
extern volatile bool g_ntp_first_sync_done;
extern volatile int32_t g_ntp_offset_ms;
