#pragma once
/* Hold-and-release flip-back from the bridge (app2) to stock
 * KitProg3 (app1): the return half of the board-verified SW5
 * mode toggle (tap = reset, hold + release = toggle, flashing
 * LED = KitProg3, solid = app2 slot).  Stock KitProg3 toggle
 * timing is press >100 ms and <2000 ms, acted on release; the
 * bridge matches it.  A >2 s press is separate (reset while
 * held, bootloader entry) and stays in main.c.
 *
 * Implemented via SPC flash writes to the two bootloadable
 * metadata rows (app_switch.c).  Hardware-unverified: the
 * bridge has never been flashed or enumerated, so this path
 * has never run on a board.  The pure helpers below are
 * host-tested (tests/host_test.c); the SPC sequence is not.
 */
#include <stdbool.h>
#include <stdint.h>

#define APP_SWITCH_ROW_SIZE 256u
/* Active-app flag byte offset within each metadata row:
 * app1 row 1023 at flash 0x3FF00 -> flag at 0x3FFD0;
 * app2 row 1022 at flash 0x3FE00 -> flag at 0x3FED0. */
#define APP_SWITCH_METADATA_ACTIVE_OFFSET 208u
#define APP_SWITCH_TOGGLE_MIN_MS 100u
#define APP_SWITCH_TOGGLE_MAX_MS 2000u

/* Stock toggle window: strictly over 100 ms, strictly under
 * 2000 ms, evaluated on release. */
static inline bool app_switch_press_is_toggle(uint32_t held_ms) {
    return held_ms > APP_SWITCH_TOGGLE_MIN_MS &&
           held_ms < APP_SWITCH_TOGGLE_MAX_MS;
}

/* Patch full metadata-row images read back from flash: app1
 * active, app2 inactive, every other byte preserved. */
static inline void app_switch_patch_metadata(
        uint8_t app1_row[APP_SWITCH_ROW_SIZE],
        uint8_t app2_row[APP_SWITCH_ROW_SIZE]) {
    app1_row[APP_SWITCH_METADATA_ACTIVE_OFFSET] = 1u;
    app2_row[APP_SWITCH_METADATA_ACTIVE_OFFSET] = 0u;
}

/* Flip the active app to app1 and reset into KitProg3.
 * On success this never returns.  On any failure it does NOT
 * reset into an unknown state: it restores what it changed,
 * blinks the LED 3 times, and returns with the bridge still
 * running.  Recovery then is hold SW5 while plugging in
 * (bootloader resets selection to app1) or the bootloader
 * host's --set-active 1. */
void app_switch_flip_to_app1(void);
