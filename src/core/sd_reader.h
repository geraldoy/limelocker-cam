#pragma once
#include <Arduino.h>

// Max files returned from a single scan
#define SD_SCAN_MAX_FILES  1000

// Scan result entry
typedef struct {
    char path[96];       // Full file path
    int64_t timestamp;   // Parsed from filename + directory
} sd_scan_entry_t;

// Initialize sd_reader (verify SD mounted)
bool sd_reader_init();

// Scan /capture/ for untagged files within time range
// Returns count of matches found (up to max_files)
// Results stored in caller-provided array
int sd_reader_scan_untagged(int64_t from_ts, int64_t to_ts,
                            sd_scan_entry_t* results, int max_files);

// Rename file to include booking_id (FAT32 metadata-only, fast)
// e.g., "14-32-15_BARRA-01.jpg" -> "14-32-15_BARRA-01_ML-4521.jpg"
bool sd_reader_rename_with_booking(const char* old_path, const char* booking_id);

// Read file contents into buffer
bool sd_reader_read_file(const char* path, uint8_t* buf, size_t buf_size, size_t* bytes_read);

// Move file from /capture/ to /uploaded/ (preserving date subdirectory)
bool sd_reader_move_to_uploaded(const char* capture_path);
