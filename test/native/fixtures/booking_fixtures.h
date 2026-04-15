/**
 * test/native/fixtures/booking_fixtures.h — Booking event test data builders
 *
 * Provides builder functions that create booking_event_t values with realistic
 * defaults. Tests override only the fields relevant to the scenario, keeping
 * test code focused on intent rather than construction boilerplate.
 *
 * Analogous to a UserFactory in web testing: each make_* function returns a
 * fully populated struct that is safe to pass to ring_push() immediately.
 *
 * Usage (from any native test suite that includes the booking_event_t type):
 *
 *   #include "../fixtures/booking_fixtures.h"
 *
 *   // In test body:
 *   booking_event_t bk = make_booking_active_now();
 *   ring_push(&bk);
 *
 * Note: BASE_TS comes from the caller's translation unit (tests define it
 * themselves so this header does not depend on test_config.h — include order
 * is flexible).
 */

#pragma once

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

// ─────────────────────────────────────────────────────────────────────────────
// Booking event type mirror (must match src/core/booking_matcher.h)
// ─────────────────────────────────────────────────────────────────────────────
#ifndef BOOKING_EVENT_T_DEFINED
#define BOOKING_EVENT_T_DEFINED
typedef struct {
    char    booking_id[32];
    uint8_t door;
    int64_t start_ts;
    int64_t end_ts;
    char    locker_id[32];
    int64_t received_at;
    bool    matched;
} booking_event_t;
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Internal helper (not part of public fixture API)
// ─────────────────────────────────────────────────────────────────────────────
static inline booking_event_t _bk_blank(void) {
    booking_event_t e;
    memset(&e, 0, sizeof(e));
    e.door      = 1;
    e.matched   = false;
    strncpy(e.locker_id, "locker-01", 31);
    return e;
}

// ─────────────────────────────────────────────────────────────────────────────
// Public fixture builders
// All timestamps are expressed relative to an anchor value `base_ts` that the
// caller supplies, so test suites can reuse their own BASE_TS constant.
// ─────────────────────────────────────────────────────────────────────────────

/**
 * A booking whose window starts 10s before `base_ts` and ends 50s after —
 * i.e. a photo captured exactly at `base_ts` will match within ±30s.
 */
static inline booking_event_t make_booking_active_at(int64_t base_ts, const char* id) {
    booking_event_t e = _bk_blank();
    strncpy(e.booking_id, id, 31);
    e.start_ts    = base_ts - 10;
    e.end_ts      = base_ts + 50;
    e.received_at = base_ts - 10;
    return e;
}

/**
 * A booking that ended `seconds_ago` seconds before `base_ts` — outside ±30s,
 * will only match if tolerance is widened to ±60s (and only if it ended < 60s ago).
 */
static inline booking_event_t make_booking_past(int64_t base_ts, int64_t seconds_ago, const char* id) {
    booking_event_t e = _bk_blank();
    strncpy(e.booking_id, id, 31);
    e.start_ts    = base_ts - seconds_ago - 60;
    e.end_ts      = base_ts - seconds_ago;
    e.received_at = e.start_ts;
    return e;
}

/**
 * A booking that starts `seconds_from_now` seconds in the future — outside any
 * current tolerance, should never match for a photo taken at `base_ts`.
 */
static inline booking_event_t make_booking_future(int64_t base_ts, int64_t seconds_from_now, const char* id) {
    booking_event_t e = _bk_blank();
    strncpy(e.booking_id, id, 31);
    e.start_ts    = base_ts + seconds_from_now;
    e.end_ts      = base_ts + seconds_from_now + 60;
    e.received_at = base_ts;
    return e;
}

/**
 * A booking that was already matched — ring_find_match should skip it.
 */
static inline booking_event_t make_booking_already_matched(int64_t base_ts, const char* id) {
    booking_event_t e = make_booking_active_at(base_ts, id);
    e.matched = true;
    return e;
}

/**
 * Build N sequential bookings and push them into a ring buffer.
 * Each booking has a 60-second window starting at base_ts + (i * 120).
 * Caller must provide a ring_push function compatible with the ring buffer state.
 *
 * Returns the number of bookings pushed.
 */
typedef void (*ring_push_fn)(const booking_event_t*);

static inline int push_sequential_bookings(int64_t base_ts, int n, ring_push_fn ring_push) {
    for (int i = 0; i < n; i++) {
        char id[32];
        snprintf(id, sizeof(id), "BKG-%04d", i);
        booking_event_t bk = _bk_blank();
        strncpy(bk.booking_id, id, 31);
        bk.start_ts    = base_ts + (int64_t)i * 120;
        bk.end_ts      = bk.start_ts + 59;
        bk.received_at = bk.start_ts;
        ring_push(&bk);
    }
    return n;
}
