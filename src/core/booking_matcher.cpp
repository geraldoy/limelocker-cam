#include "booking_matcher.h"
#include "sd_reader.h"
#include "../config.h"
#include "../network/ntp_sync.h"
#include <time.h>

static bool s_initialized = false;

// Ring buffer: last 100 booking events (~10KB)
static booking_event_t s_ring[BOOKING_RING_SIZE];
static int s_ring_count = 0;
static int s_ring_head = 0;  // Next write position

// Expire threshold: 48 hours in seconds
#define EXPIRE_THRESHOLD_S  (48 * 3600)

// ============================================================
// Ring buffer management (Task 2)
// ============================================================

static void ring_push(const booking_event_t* event) {
    // Check for duplicate booking_id
    for (int i = 0; i < s_ring_count; i++) {
        int idx = (s_ring_head - s_ring_count + i + BOOKING_RING_SIZE) % BOOKING_RING_SIZE;
        if (strcmp(s_ring[idx].booking_id, event->booking_id) == 0) {
            log_d("Booking %s already in ring buffer, skipping", event->booking_id);
            return;
        }
    }

    if (s_ring_count >= BOOKING_RING_SIZE) {
        log_w("Ring buffer full (%d), evicting oldest", BOOKING_RING_SIZE);
    } else {
        s_ring_count++;
    }

    memcpy(&s_ring[s_ring_head], event, sizeof(booking_event_t));
    s_ring_head = (s_ring_head + 1) % BOOKING_RING_SIZE;
}

// Find booking matching a capture timestamp within tolerance
// Returns index into s_ring or -1 if no match
static int ring_find_match(int64_t capture_ts, int32_t tolerance_s) {
    for (int i = 0; i < s_ring_count; i++) {
        int idx = (s_ring_head - s_ring_count + i + BOOKING_RING_SIZE) % BOOKING_RING_SIZE;
        if (s_ring[idx].matched) continue;

        if (capture_ts >= s_ring[idx].start_ts - tolerance_s &&
            capture_ts <= s_ring[idx].end_ts + tolerance_s) {
            return idx;
        }
    }
    return -1;
}

static void ring_expire() {
    int64_t now = (int64_t)time(NULL);
    if (now < 1767225600) return;  // Time not valid yet

    int64_t cutoff = now - EXPIRE_THRESHOLD_S;
    int expired = 0;

    // Expire from tail (oldest entries)
    while (s_ring_count > 0) {
        int tail = (s_ring_head - s_ring_count + BOOKING_RING_SIZE) % BOOKING_RING_SIZE;
        if (s_ring[tail].received_at < cutoff) {
            s_ring_count--;
            expired++;
        } else {
            break;
        }
    }

    if (expired > 0) {
        log_d("Ring expired %d bookings older than 48h", expired);
    }
}

// ============================================================
// Direction A: Booking seeks photo (Task 3)
// ============================================================

static void try_match_booking_to_photo(int ring_idx) {
    booking_event_t* b = &s_ring[ring_idx];

    // Scan SD for untagged files within time window
    // Allocate scan results on stack (small: 10 entries for targeted scan)
    sd_scan_entry_t results[10];

    // Try +/-30s first
    int64_t from_ts = b->start_ts - BOOKING_TIME_TOLERANCE_S;
    int64_t to_ts = b->end_ts + BOOKING_TIME_TOLERANCE_S;

    int found = sd_reader_scan_untagged(from_ts, to_ts, results, 10);

    if (found == 0) {
        // Auto-widen to +/-60s (AC: #3)
        log_w("MATCH_WIDENED booking=%s (30s->60s)", b->booking_id);
        from_ts = b->start_ts - (BOOKING_TIME_TOLERANCE_S * 2);
        to_ts = b->end_ts + (BOOKING_TIME_TOLERANCE_S * 2);
        found = sd_reader_scan_untagged(from_ts, to_ts, results, 10);
    }

    if (found > 0) {
        // Match the closest file
        if (sd_reader_rename_with_booking(results[0].path, b->booking_id)) {
            b->matched = true;
            log_i("MATCH booking=%s file=%s", b->booking_id, results[0].path);
        }
    } else {
        log_d("No photo match for booking=%s (stays in ring)", b->booking_id);
    }
}

// ============================================================
// Direction B: Photo seeks booking (Task 4)
// ============================================================

static void try_match_capture_to_booking(const capture_result_t* result) {
    if (!result->valid || result->filename[0] == '\0') return;

    // Already tagged (has booking_id in capture_request)?
    if (result->booking_id[0] != '\0') {
        log_d("Capture already tagged: %s", result->booking_id);
        return;
    }

    // Search ring buffer at +/-30s
    int idx = ring_find_match(result->timestamp, BOOKING_TIME_TOLERANCE_S);

    if (idx < 0) {
        // Try widened tolerance
        idx = ring_find_match(result->timestamp, BOOKING_TIME_TOLERANCE_S * 2);
        if (idx >= 0) {
            log_w("MATCH_WIDENED capture=%s (30s->60s)", result->filename);
        }
    }

    if (idx >= 0) {
        if (sd_reader_rename_with_booking(result->filename, s_ring[idx].booking_id)) {
            s_ring[idx].matched = true;
            log_i("MATCH capture=%s booking=%s", result->filename, s_ring[idx].booking_id);
        }
    }
}

// ============================================================
// Public API
// ============================================================

void booking_matcher_init() {
    if (s_initialized) return;

    memset(s_ring, 0, sizeof(s_ring));
    s_ring_count = 0;
    s_ring_head = 0;

    sd_reader_init();

    s_initialized = true;
    log_i("Booking matcher initialized (ring=%d slots, tolerance=%ds)",
          BOOKING_RING_SIZE, BOOKING_TIME_TOLERANCE_S);
}

void booking_matcher_loop() {
    if (!s_initialized) return;

    // Process capture results from Core 0 (non-blocking)
    capture_result_t result;
    if (xQueueReceive(g_capture_result_queue, &result, 0) == pdTRUE) {
        log_d("Capture result: %s (%u bytes, valid=%d)",
              result.filename, result.file_size, result.valid);
        try_match_capture_to_booking(&result);
    }

    // Expire stale ring buffer entries periodically
    static unsigned long s_last_expire = 0;
    unsigned long now = millis();
    if (now - s_last_expire >= 60000) {  // Every minute
        s_last_expire = now;
        ring_expire();
    }
}

void booking_matcher_on_booking(const booking_event_t* event) {
    if (!s_initialized || !event) return;

    log_i("Booking event: id=%s door=%d locker=%s",
          event->booking_id, event->door, event->locker_id);

    ring_push(event);

    // Direction A: scan SD for matching photo
    int idx = (s_ring_head - 1 + BOOKING_RING_SIZE) % BOOKING_RING_SIZE;
    try_match_booking_to_photo(idx);
}

void booking_matcher_on_capture(const capture_result_t* result) {
    if (!s_initialized || !result) return;
    try_match_capture_to_booking(result);
}
