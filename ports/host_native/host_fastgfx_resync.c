/*
 * host_fastgfx_resync.c — native resync hook.
 *
 * host_sleep_us is wall-clock accurate, but the program between two
 * FASTGFX SYNCs can still take longer than a frame: a slow frame, a
 * PAUSE (a game's beep), the process stopped or swapped out. Without a
 * resync the deadline is then left in the past and SYNC stops sleeping
 * until it has caught up, so the program runs flat out (a game at twice
 * its speed, an X server buried in frames) for as long as it was late.
 * A PicoMite's SYNC waits for the next frame instead; so does this, once
 * the deadline is more than two frames behind (as host_wasm's does).
 */

#include <stdint.h>
#include "host_time.h"

uint64_t host_fastgfx_resync_after_sleep(uint64_t next_sync_us, uint64_t frame_us) {
    uint64_t now = host_time_us_64();
    if (next_sync_us + 2 * frame_us < now) {
        return now + frame_us;
    }
    return next_sync_us;
}
