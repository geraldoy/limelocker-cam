#pragma once
#include <Arduino.h>
#include "../types.h"

// Initialize SD card (board-specific: SD_MMC or SPI SD)
// Includes SPI bus reset (E2), mount, health check, marker file
bool sd_writer_init(const char* camera_id);

// Save JPEG buffer to SD: /capture/YYYY/MM/DD/HH-MM-SS_{camera_id}.jpg
// Populates result->filename with the full path
bool sd_writer_save(const uint8_t* buf, size_t len, const char* camera_id,
                    const char* booking_id, capture_result_t* result);

// Check SD capacity and cleanup if >80% full
void sd_writer_check_capacity();

// Status getters for heartbeat
bool sd_writer_is_ok();
bool sd_writer_is_new_sd();
uint32_t sd_writer_free_pct();

// Format SD card to FAT32 (WARNING: deletes all data!)
// confirm=true: user explicitly requested (e.g., via MQTT command)
// confirm=false: auto-format on detection (if NVS flag set)
// Returns true if format succeeded
bool sd_writer_format(bool confirm);
