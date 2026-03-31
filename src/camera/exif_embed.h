#pragma once
#include <Arduino.h>

// Embed minimal EXIF APP1 segment into JPEG buffer in PSRAM
// Inserts after SOI (FF D8), shifts existing data
// Returns true if successful, updates *len with new buffer length
// buf must have headroom for ~300 extra bytes (PSRAM has ample space)
bool exif_embed(uint8_t* buf, size_t* len, size_t buf_capacity,
                const char* camera_id, const char* locker_id,
                const char* booking_id, const char* timestamp,
                const char* fw_version);
