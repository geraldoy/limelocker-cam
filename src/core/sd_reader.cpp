#include "sd_reader.h"
#include "../config.h"
#include "../camera/sd_writer.h"
#include <FS.h>
#include <time.h>

// Board-specific SD filesystem
#if HAS_SD_MMC
  #include <SD_MMC.h>
  #define SD_FS SD_MMC
  #define SD_PREFIX "/sdcard"
#elif HAS_SD_SPI
  #include <SD.h>
  #define SD_FS SD
  #define SD_PREFIX ""
#endif

static bool s_initialized = false;

bool sd_reader_init() {
    if (s_initialized) return true;

    if (!sd_writer_is_ok()) {
        log_w("sd_reader: SD not available");
        return false;
    }

    s_initialized = true;
    log_i("sd_reader initialized");
    return true;
}

// Parse timestamp from path: .../YYYY/MM/DD/HH-MM-SS_...
// Returns epoch seconds or 0 on failure
static int64_t parse_timestamp_from_path(const char* path) {
    // Find date components from directory: /capture/YYYY/MM/DD/
    // Find time from filename: HH-MM-SS_
    const char* capture = strstr(path, "/capture/");
    if (!capture) return 0;

    int year, month, day, hour, minute, second;

    // Parse /capture/YYYY/MM/DD/
    const char* date_start = capture + 9;  // skip "/capture/"
    if (sscanf(date_start, "%d/%d/%d/", &year, &month, &day) != 3) return 0;

    // Find filename part (last '/')
    const char* filename = strrchr(path, '/');
    if (!filename) return 0;
    filename++;  // skip '/'

    // Parse HH-MM-SS from filename
    if (sscanf(filename, "%d-%d-%d_", &hour, &minute, &second) != 3) return 0;

    struct tm t = {0};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = minute;
    t.tm_sec = second;

    return (int64_t)mktime(&t);
}

// Check if filename is untagged (only 1 underscore: HH-MM-SS_cameraid.jpg)
static bool is_untagged(const char* filename) {
    int underscores = 0;
    for (const char* p = filename; *p; p++) {
        if (*p == '_') underscores++;
    }
    // HH-MM-SS_camera_id.jpg = could have underscores in camera_id
    // Tagged adds _booking_id before .jpg
    // Simpler: check if there are 2+ underscore groups
    // Actually: count segments. Untagged = HH-MM-SS_{camera_id}.jpg
    // Tagged = HH-MM-SS_{camera_id}_{booking_id}.jpg
    // The booking_id is the LAST segment before .jpg
    // Count underscores after the time part
    const char* after_time = strchr(filename, '_');
    if (!after_time) return true;  // No underscore = weird, treat as untagged
    after_time++;  // skip first underscore

    // If there's another underscore after camera_id, it's tagged
    const char* second = strchr(after_time, '_');
    if (!second) return true;  // Only one underscore segment = untagged

    // Could be camera_id with underscore (e.g., BARRA_01)
    // Heuristic: if the last segment before .jpg looks like a booking_id, it's tagged
    // For now: 2+ underscores = tagged
    return false;
}

int sd_reader_scan_untagged(int64_t from_ts, int64_t to_ts,
                            sd_scan_entry_t* results, int max_files) {
    if (!s_initialized || !sd_writer_is_ok()) return 0;
    if (!results || max_files <= 0) return 0;

    int found = 0;
    char base[32];
    snprintf(base, sizeof(base), "%s/capture", SD_PREFIX);

    File root = SD_FS.open(base);
    if (!root || !root.isDirectory()) return 0;

    // Iterate year/month/day directories
    File year_dir = root.openNextFile();
    while (year_dir && found < max_files) {
        if (!year_dir.isDirectory()) { year_dir = root.openNextFile(); continue; }

        File month_parent = SD_FS.open(year_dir.path());
        File month_dir = month_parent.openNextFile();
        while (month_dir && found < max_files) {
            if (!month_dir.isDirectory()) { month_dir = month_parent.openNextFile(); continue; }

            File day_parent = SD_FS.open(month_dir.path());
            File day_dir = day_parent.openNextFile();
            while (day_dir && found < max_files) {
                if (!day_dir.isDirectory()) { day_dir = day_parent.openNextFile(); continue; }

                File file_dir = SD_FS.open(day_dir.path());
                File f = file_dir.openNextFile();
                while (f && found < max_files) {
                    if (!f.isDirectory()) {
                        const char* name = f.name();
                        const char* fpath = f.path();

                        if (strstr(name, ".jpg") && is_untagged(name)) {
                            int64_t ts = parse_timestamp_from_path(fpath);
                            if (ts >= from_ts && ts <= to_ts) {
                                strncpy(results[found].path, fpath, sizeof(results[found].path) - 1);
                                results[found].timestamp = ts;
                                found++;
                            }
                        }
                    }
                    f = file_dir.openNextFile();
                }
                file_dir.close();
                day_dir = day_parent.openNextFile();
            }
            day_parent.close();
            month_dir = month_parent.openNextFile();
        }
        month_parent.close();
        year_dir = root.openNextFile();
    }
    root.close();

    return found;
}

bool sd_reader_rename_with_booking(const char* old_path, const char* booking_id) {
    if (!old_path || !booking_id || booking_id[0] == '\0') return false;

    // Build new path: insert _booking_id before .jpg
    char new_path[128];
    const char* dot = strrchr(old_path, '.');
    if (!dot) return false;

    size_t prefix_len = dot - old_path;
    if (prefix_len + strlen(booking_id) + 6 > sizeof(new_path)) {
        log_e("sd_reader: rename path too long");
        return false;
    }

    memcpy(new_path, old_path, prefix_len);
    new_path[prefix_len] = '_';
    strcpy(new_path + prefix_len + 1, booking_id);
    strcat(new_path, dot);  // Append .jpg

    if (!SD_FS.rename(old_path, new_path)) {
        log_e("sd_reader: rename failed %s -> %s", old_path, new_path);
        return false;
    }

    log_i("sd_reader: renamed %s -> %s", old_path, new_path);
    return true;
}

bool sd_reader_read_file(const char* path, uint8_t* buf, size_t buf_size, size_t* bytes_read) {
    File f = SD_FS.open(path, FILE_READ);
    if (!f) {
        log_e("sd_reader: cannot open %s", path);
        return false;
    }

    size_t fsize = f.size();
    if (fsize > buf_size) {
        log_e("sd_reader: file too large %u > %u", fsize, buf_size);
        f.close();
        return false;
    }

    *bytes_read = f.read(buf, buf_size);
    f.close();

    return (*bytes_read == fsize);
}

bool sd_reader_move_to_uploaded(const char* capture_path) {
    if (!capture_path) return false;

    // Replace /capture/ with /uploaded/ in path
    const char* sub = strstr(capture_path, "/capture/");
    if (!sub) return false;

    char new_path[128];
    size_t prefix_len = sub - capture_path;
    memcpy(new_path, capture_path, prefix_len);
    strcpy(new_path + prefix_len, "/uploaded/");
    strcat(new_path, sub + 9);  // Skip "/capture/"

    // Create directory structure for uploaded
    // Extract dir portion
    char dir[96];
    strncpy(dir, new_path, sizeof(dir) - 1);
    char* last_slash = strrchr(dir, '/');
    if (last_slash) *last_slash = '\0';

    // Create nested dirs
    char mkdir_buf[96];
    // Year
    char* p = strchr(dir + prefix_len + 10, '/');  // after /uploaded/
    if (p) {
        size_t l = p - dir;
        memcpy(mkdir_buf, dir, l);
        mkdir_buf[l] = '\0';
        SD_FS.mkdir(mkdir_buf);
    }
    // Month
    if (p) p = strchr(p + 1, '/');
    if (p) {
        size_t l = p - dir;
        memcpy(mkdir_buf, dir, l);
        mkdir_buf[l] = '\0';
        SD_FS.mkdir(mkdir_buf);
    }
    // Day
    SD_FS.mkdir(dir);

    if (!SD_FS.rename(capture_path, new_path)) {
        log_e("sd_reader: move failed %s -> %s", capture_path, new_path);
        return false;
    }

    log_i("sd_reader: moved to uploaded %s", new_path);
    return true;
}
