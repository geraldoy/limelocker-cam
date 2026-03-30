#include "motion_detect.h"
#include "../config.h"

static bool s_initialized = false;
static bool s_enabled = false;
static bool s_first_frame = true;
static uint8_t* s_prev_frame = NULL;
static unsigned long s_last_motion_time = 0;
static bool s_motion_detected = false;

// Expected QVGA grayscale frame size: 320 x 240 = 76,800 bytes
#define MOTION_QVGA_WIDTH   320
#define MOTION_QVGA_HEIGHT  240
#define MOTION_FRAME_SIZE   (MOTION_QVGA_WIDTH * MOTION_QVGA_HEIGHT)

// Block-based comparison: 8x8 blocks over 320x240 = 40x30 = 1,200 blocks
#define MOTION_BLOCK_SIZE   8
#define MOTION_BLOCKS_X     (MOTION_QVGA_WIDTH / MOTION_BLOCK_SIZE)   // 40
#define MOTION_BLOCKS_Y     (MOTION_QVGA_HEIGHT / MOTION_BLOCK_SIZE)  // 30
#define MOTION_TOTAL_BLOCKS (MOTION_BLOCKS_X * MOTION_BLOCKS_Y)       // 1,200

bool motion_detect_init() {
    if (s_initialized) return s_enabled;

    // Allocate 1 QVGA grayscale buffer in PSRAM (~77KB) for previous frame reference
    // Current frame comes from camera frame buffer (no second allocation needed)
    s_prev_frame = (uint8_t*)ps_malloc(MOTION_FRAME_SIZE);

    if (!s_prev_frame) {
        log_e("Motion detect: PSRAM allocation failed (%d bytes)", MOTION_FRAME_SIZE);
        s_enabled = false;
        s_initialized = true;
        return false;
    }

    // First frame is reference — will skip first comparison
    memset(s_prev_frame, 0, MOTION_FRAME_SIZE);
    s_first_frame = true;
    s_last_motion_time = 0;
    s_motion_detected = false;
    s_enabled = true;
    s_initialized = true;

    log_i("Motion detect initialized: 1x QVGA grayscale buffer (%d bytes) in PSRAM",
          MOTION_FRAME_SIZE);
    log_i("Block comparison: %dx%d blocks (%dx%d pixels), threshold=%d%%",
          MOTION_BLOCKS_X, MOTION_BLOCKS_Y, MOTION_BLOCK_SIZE, MOTION_BLOCK_SIZE,
          MOTION_THRESHOLD_PCT);

    return true;
}

bool motion_detect_check(const uint8_t* frame, size_t len) {
    if (!s_enabled) return false;

    // Validate frame size
    if (len != MOTION_FRAME_SIZE) {
        log_w("Motion detect: unexpected frame size %u (expected %d)", len, MOTION_FRAME_SIZE);
        return false;
    }

    // First frame after init — store as reference, no comparison
    if (s_first_frame) {
        memcpy(s_prev_frame, frame, MOTION_FRAME_SIZE);
        s_first_frame = false;
        log_d("Motion detect: first frame stored as reference");
        return false;
    }

    // Block-based comparison: compute average difference per 8x8 block
    uint32_t changed_blocks = 0;

    for (int by = 0; by < MOTION_BLOCKS_Y; by++) {
        for (int bx = 0; bx < MOTION_BLOCKS_X; bx++) {
            uint32_t block_diff = 0;

            for (int py = 0; py < MOTION_BLOCK_SIZE; py++) {
                int row = by * MOTION_BLOCK_SIZE + py;
                int col_start = bx * MOTION_BLOCK_SIZE;
                int idx = row * MOTION_QVGA_WIDTH + col_start;

                for (int px = 0; px < MOTION_BLOCK_SIZE; px++) {
                    int diff = (int)frame[idx + px] - (int)s_prev_frame[idx + px];
                    block_diff += (diff < 0) ? -diff : diff;
                }
            }

            // Average difference per pixel in this block
            uint32_t avg_diff = block_diff / (MOTION_BLOCK_SIZE * MOTION_BLOCK_SIZE);

            if (avg_diff > MOTION_PER_PIXEL_THRESH) {
                changed_blocks++;
            }
        }
    }

    // Store current frame as new reference
    memcpy(s_prev_frame, frame, MOTION_FRAME_SIZE);

    // Calculate percentage of changed blocks
    uint32_t changed_pct = (changed_blocks * 100) / MOTION_TOTAL_BLOCKS;

    s_motion_detected = (changed_pct > MOTION_THRESHOLD_PCT);

    log_d("Motion detect: %u/%d blocks changed (%u%%) — %s",
          changed_blocks, MOTION_TOTAL_BLOCKS, changed_pct,
          s_motion_detected ? "MOTION" : "quiet");

    return s_motion_detected;
}

bool motion_detect_is_triggered() {
    if (!s_enabled || !s_motion_detected) return false;

    unsigned long now = millis();

    // Debounce: skip if within MOTION_DEBOUNCE_MS of last trigger
    if (s_last_motion_time > 0 && (now - s_last_motion_time) < MOTION_DEBOUNCE_MS) {
        log_d("Motion debounce: %lums since last trigger (threshold %dms)",
              now - s_last_motion_time, MOTION_DEBOUNCE_MS);
        return false;
    }

    // Trigger! Update last motion time
    s_last_motion_time = now;
    s_motion_detected = false;  // Reset until next detection
    log_i("Motion TRIGGERED (debounce passed)");
    return true;
}

bool motion_detect_is_enabled() {
    return s_enabled;
}
