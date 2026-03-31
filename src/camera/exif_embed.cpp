#include "exif_embed.h"
#include <string.h>

// EXIF tag IDs (IFD0)
#define TAG_IMAGE_DESCRIPTION  0x010E
#define TAG_MAKE               0x010F
#define TAG_MODEL              0x0110
#define TAG_SOFTWARE           0x0131
#define TAG_DATETIME           0x0132

// EXIF type: ASCII string
#define TYPE_ASCII  2

// Write 16-bit big-endian
static void put_u16be(uint8_t* p, uint16_t v) {
    p[0] = (v >> 8) & 0xFF;
    p[1] = v & 0xFF;
}

// Write 32-bit big-endian
static void put_u32be(uint8_t* p, uint32_t v) {
    p[0] = (v >> 24) & 0xFF;
    p[1] = (v >> 16) & 0xFF;
    p[2] = (v >> 8) & 0xFF;
    p[3] = v & 0xFF;
}

// Write one IFD entry (12 bytes): tag, type, count, value/offset
static uint8_t* write_ifd_entry(uint8_t* p, uint16_t tag, uint32_t count, uint32_t offset) {
    put_u16be(p, tag);        p += 2;
    put_u16be(p, TYPE_ASCII); p += 2;
    put_u32be(p, count);      p += 4;
    put_u32be(p, offset);     p += 4;
    return p;
}

bool exif_embed(uint8_t* buf, size_t* len, size_t buf_capacity,
                const char* camera_id, const char* locker_id,
                const char* booking_id, const char* timestamp,
                const char* fw_version) {
    if (!buf || !len || *len < 4) return false;

    // Verify JPEG SOI
    if (buf[0] != 0xFF || buf[1] != 0xD8) {
        log_e("EXIF: not a JPEG (no SOI)");
        return false;
    }

    // Defaults for missing fields (AC: #7)
    if (!camera_id || camera_id[0] == '\0') camera_id = "UNKNOWN";
    if (!locker_id || locker_id[0] == '\0') locker_id = "UNASSIGNED";
    if (!fw_version || fw_version[0] == '\0') fw_version = "LimeLocker-Cam";

    // Build software string: "LimeLocker-Cam X.Y.Z"
    char sw_str[48];
    snprintf(sw_str, sizeof(sw_str), "LimeLocker-Cam %s", fw_version);

    // Determine tag count (omit booking_id if empty)
    bool has_booking = (booking_id && booking_id[0] != '\0');
    int tag_count = has_booking ? 5 : 4;

    // String lengths (including null terminator for EXIF ASCII)
    uint32_t len_datetime = timestamp ? strlen(timestamp) + 1 : 1;
    uint32_t len_make = strlen(camera_id) + 1;
    uint32_t len_model = strlen(locker_id) + 1;
    uint32_t len_sw = strlen(sw_str) + 1;
    uint32_t len_desc = has_booking ? strlen(booking_id) + 1 : 0;

    // Calculate EXIF APP1 segment size
    // APP1 structure:
    //   2 bytes: APP1 marker (FF E1)
    //   2 bytes: segment length (excl marker)
    //   6 bytes: "Exif\0\0"
    //   8 bytes: TIFF header (byte order "MM", magic 0x002A, IFD0 offset)
    //   2 bytes: IFD entry count
    //   tag_count * 12 bytes: IFD entries
    //   4 bytes: next IFD pointer (0x00000000 = no more IFDs)
    //   string data area

    uint32_t tiff_start = 0;  // offset from start of TIFF header
    uint32_t ifd_size = 2 + (tag_count * 12) + 4;
    uint32_t ifd_offset = 8;  // IFD0 starts right after TIFF header
    uint32_t data_offset = ifd_offset + ifd_size;

    // Calculate string offsets relative to TIFF header start
    uint32_t off_datetime = data_offset;
    uint32_t off_make = off_datetime + len_datetime;
    uint32_t off_model = off_make + len_make;
    uint32_t off_sw = off_model + len_model;
    uint32_t off_desc = off_sw + len_sw;

    uint32_t total_data = len_datetime + len_make + len_model + len_sw + len_desc;
    uint32_t tiff_size = 8 + ifd_size + total_data;  // TIFF header + IFD + strings
    uint32_t app1_data_size = 6 + tiff_size;          // "Exif\0\0" + TIFF
    uint32_t app1_total = 2 + 2 + app1_data_size;     // marker + length + data

    // Check buffer capacity
    if (*len + app1_total > buf_capacity) {
        log_e("EXIF: buffer overflow (%u + %u > %u)", *len, app1_total, buf_capacity);
        return false;
    }

    // Shift existing JPEG data to make room after SOI (2 bytes)
    memmove(buf + 2 + app1_total, buf + 2, *len - 2);

    // Build APP1 segment at buf+2
    uint8_t* p = buf + 2;

    // APP1 marker
    *p++ = 0xFF;
    *p++ = 0xE1;

    // Segment length (big-endian, excludes marker bytes)
    put_u16be(p, (uint16_t)app1_data_size); p += 2;

    // "Exif\0\0"
    memcpy(p, "Exif\0", 6); p += 6;

    // TIFF header (big-endian / Motorola byte order)
    uint8_t* tiff_base = p;
    *p++ = 'M'; *p++ = 'M';     // Big-endian
    put_u16be(p, 0x002A); p += 2; // TIFF magic
    put_u32be(p, ifd_offset); p += 4;  // Offset to IFD0

    // IFD0: entry count
    put_u16be(p, (uint16_t)tag_count); p += 2;

    // IFD entries (must be in ascending tag order per EXIF spec)
    if (has_booking) {
        p = write_ifd_entry(p, TAG_IMAGE_DESCRIPTION, len_desc, off_desc);
    }
    p = write_ifd_entry(p, TAG_MAKE, len_make, off_make);
    p = write_ifd_entry(p, TAG_MODEL, len_model, off_model);
    p = write_ifd_entry(p, TAG_SOFTWARE, len_sw, off_sw);
    p = write_ifd_entry(p, TAG_DATETIME, len_datetime, off_datetime);

    // Next IFD pointer (none)
    put_u32be(p, 0); p += 4;

    // String data area
    if (timestamp) {
        memcpy(p, timestamp, len_datetime - 1); p += len_datetime - 1;
    }
    *p++ = '\0';

    memcpy(p, camera_id, len_make - 1); p += len_make - 1;
    *p++ = '\0';

    memcpy(p, locker_id, len_model - 1); p += len_model - 1;
    *p++ = '\0';

    memcpy(p, sw_str, len_sw - 1); p += len_sw - 1;
    *p++ = '\0';

    if (has_booking) {
        memcpy(p, booking_id, len_desc - 1); p += len_desc - 1;
        *p++ = '\0';
    }

    // Update buffer length
    *len += app1_total;

    // Validate JPEG integrity after embedding (AC: #6)
    if (buf[0] != 0xFF || buf[1] != 0xD8 || buf[2] != 0xFF) {
        log_e("EXIF: JPEG header corrupted after embed!");
        return false;
    }
    if (buf[*len - 2] != 0xFF || buf[*len - 1] != 0xD9) {
        log_e("EXIF: JPEG footer corrupted after embed!");
        return false;
    }

    return true;
}
