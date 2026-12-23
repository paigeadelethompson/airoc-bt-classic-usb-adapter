/* Flip-back to stock KitProg3 (app1) via SPC flash writes.
 *
 * Sequence sourced from Arch TRM ch.41/34 and the Registers
 * TRM; register addresses in psoc5lp_regs.h.  This mirrors
 * what stock app_switch does: rewrite both metadata rows with
 * the active flags flipped (app1 row first), flush the cache,
 * verify, reset.  Hardware-unverified: never flashed, never
 * enumerated, this code has never run on a board.
 *
 * Unknowns, stated plainly:
 * - SmartWrite algorithm download: whether the SPC flash
 *   algorithm must be downloaded before Write Row is not
 *   sourced.  The stock bootloader main called CySetTemp()
 *   before launching the app, so the algorithm is likely
 *   already loaded.  If it is not, SPC returns a
 *   SmartWrite/status error and the failure path below
 *   handles it (no reset, error blink, bridge keeps running).
 * - ECC/config bytes in the row latch: ECC is disabled in
 *   both stock designs (CYDEV_ECC_ENABLE=False in both
 *   .cydwr), so the latch is 288 B = 256 data + 32 config.
 *   The config bytes written here are zeros: stock .cyacd
 *   metadata-row ECC/config bytes are zero (parsed earlier).
 *   CYDEV_ECC_BASE was not sourced, so the existing config
 *   bytes are not read back.  Unverified.
 * - No watchdog is known to be running; none is fed here.
 *
 * Failure at any step: do not reset into an unknown state.
 * Restore WAITPIPE and interrupts, blink the LED 3 times
 * (distinct from solid = bridge/app2 and flashing =
 * KitProg3), and stay in the bridge.  Recovery is hold SW5
 * while plugging in (the bootloader resets selection to
 * app1) or the bootloader host's --set-active 1.
 */
#include "app_switch.h"
#include "bridge.h" /* board_led(), board_millis() */
#include "psoc5lp_regs.h"
#include <string.h>

/* Metadata rows: app1 row 1023, app2 row 1022.  In SPC
 * commands the flash is array 3 and rows are numbered within
 * the array: 3*256 + 255 = 1023, 3*256 + 254 = 1022. */
#define SPC_FLASH_ARRAY 3u
#define SPC_ROW_APP1_METADATA 255u /* global row 1023 */
#define SPC_ROW_APP2_METADATA 254u /* global row 1022 */
#define FLASH_APP1_METADATA ((const uint8_t *)0x3ff00u)
#define FLASH_APP2_METADATA ((const uint8_t *)0x3fe00u)
#define FLASH_APP1_ACTIVE REG8(0x3ffd0u) /* row + offset 208 */
#define FLASH_APP2_ACTIVE REG8(0x3fed0u)

/* Poll bound instead of a time timeout: interrupts are masked
 * during SPC, so SysTick/board_millis() is frozen and cannot
 * time anything.  At 72 MHz master and roughly 6 cycles per
 * poll iteration (volatile byte read, test, decrement,
 * branch), 12M iterations is on the order of 1 s; at the
 * 24 MHz PLL-failure fallback it is a few seconds.  Either
 * way it is far beyond a row write and only bounds how long
 * a wedged SPC can stall the bridge before the failure path. */
#define SPC_POLL_LIMIT 12000000u

/* Static, not stack: 512 B of row images on an unknown-size
 * Cortex-M stack is not worth the risk. */
static uint8_t app1_row[APP_SWITCH_ROW_SIZE];
static uint8_t app2_row[APP_SWITCH_ROW_SIZE];

static void nop2(void) {
    __asm volatile ("nop");
    __asm volatile ("nop");
}

#if defined(__arm__) || defined(__thumb__)
static uint32_t irq_mask(void) {
    uint32_t primask;
    __asm volatile ("mrs %0, primask" : "=r" (primask));
    __asm volatile ("cpsid i" ::: "memory");
    return primask;
}
static void irq_restore(uint32_t primask) {
    if (!(primask & 1u))
        __asm volatile ("cpsie i" ::: "memory");
}
#else
/* Host syntax-check stub only; the target is Cortex-M3. */
static uint32_t irq_mask(void) { return 0; }
static void irq_restore(uint32_t primask) { (void)primask; }
#endif

/* Wait for SPC idle (SPC_SR bit1).  0 ok, -1 timeout. */
static int spc_wait_idle(void) {
    for (uint32_t i = 0; i < SPC_POLL_LIMIT; i++) {
        if (SPC_SR & SPC_SR_IDLE)
            return 0;
    }
    return -1;
}

/* After a command: poll idle, then require status bits [7:2]
 * == 0 (any nonzero status, e.g. SmartWrite not loaded, is a
 * failure). */
static int spc_wait_done(void) {
    if (spc_wait_idle() != 0)
        return -1;
    return (SPC_SR >> 2) ? -1 : 0;
}

/* Poll data-ready (SPC_SR bit0) and read one result byte. */
static int spc_read_result(uint8_t *out) {
    for (uint32_t i = 0; i < SPC_POLL_LIMIT; i++) {
        if (SPC_SR & SPC_SR_DATA_READY) {
            *out = SPC_CPU_DATA;
            return 0;
        }
    }
    return -1;
}

/* Command framing: wait idle, then bytes 0xB6,
 * (0xD3 + cmd) & 0xFF, cmd, params to SPC_CPU_DATA.  Caller
 * finishes with spc_wait_done() (or result reads + that). */
static int spc_begin(uint8_t cmd) {
    if (spc_wait_idle() != 0)
        return -1;
    SPC_CPU_DATA = 0xb6u;
    SPC_CPU_DATA = (uint8_t)(0xd3u + cmd);
    SPC_CPU_DATA = cmd;
    return 0;
}

/* Get Temp: B6 E1 0E 03; result is sign byte then magnitude
 * byte, then idle/status.  Called twice by the caller, second
 * reading kept (first is a warm-up/settling read). */
static int spc_get_temp(uint8_t *sign, uint8_t *magnitude) {
    if (spc_begin(0x0eu) != 0)
        return -1;
    SPC_CPU_DATA = SPC_FLASH_ARRAY;
    if (spc_read_result(sign) != 0)
        return -1;
    if (spc_read_result(magnitude) != 0)
        return -1;
    return spc_wait_done();
}

/* Load Row: B6 D5 02 03 <256 data + 32 config bytes>.
 * Config bytes are zeros (see header comment: stock .cyacd
 * metadata-row ECC/config bytes are zero, ECC disabled in
 * both stock designs, CYDEV_ECC_BASE not sourced so not read
 * back; unverified). */
static int spc_load_row(const uint8_t row[APP_SWITCH_ROW_SIZE]) {
    if (spc_begin(0x02u) != 0)
        return -1;
    SPC_CPU_DATA = SPC_FLASH_ARRAY;
    for (uint32_t i = 0; i < APP_SWITCH_ROW_SIZE; i++)
        SPC_CPU_DATA = row[i];
    for (uint32_t i = 0; i < 32u; i++)
        SPC_CPU_DATA = 0u;
    return spc_wait_done();
}

/* Write Row: B6 D8 05 03 00 <row-in-array> <sign> <magnitude>.
 * The 00 is the row-number high byte within array 3. */
static int spc_write_row(uint8_t row_in_array, uint8_t sign,
                         uint8_t magnitude) {
    if (spc_begin(0x05u) != 0)
        return -1;
    SPC_CPU_DATA = SPC_FLASH_ARRAY;
    SPC_CPU_DATA = 0u;
    SPC_CPU_DATA = row_in_array;
    SPC_CPU_DATA = sign;
    SPC_CPU_DATA = magnitude;
    return spc_wait_done();
}

static int spc_rewrite_row(const uint8_t row[APP_SWITCH_ROW_SIZE],
                           uint8_t row_in_array, uint8_t sign,
                           uint8_t magnitude) {
    if (spc_load_row(row) != 0)
        return -1;
    return spc_write_row(row_in_array, sign, magnitude);
}

/* Error indication: 3 blinks, then back to whatever
 * bridge_task drives (solid while USB-configured).  Blocking
 * ~1 s; USB/UART are polled and stall for the duration, which
 * is acceptable on an already-failed path.  Interrupts must
 * be restored before this so board_millis() advances. */
static void blink_error(void) {
    for (int i = 0; i < 3; i++) {
        board_led(false);
        uint32_t t = board_millis();
        while (board_millis() - t < 150u) {}
        board_led(true);
        t = board_millis();
        while (board_millis() - t < 150u) {}
    }
}

void app_switch_flip_to_app1(void) {
    /* Read full metadata rows from flash and patch only the
     * active bytes; everything else is preserved. */
    memcpy(app1_row, FLASH_APP1_METADATA, APP_SWITCH_ROW_SIZE);
    memcpy(app2_row, FLASH_APP2_METADATA, APP_SWITCH_ROW_SIZE);
    app_switch_patch_metadata(app1_row, app2_row);

    uint32_t primask = irq_mask();
    uint8_t saved_waitpipe = PANTHER_WAITPIPE;
    PANTHER_WAITPIPE = (uint8_t)(saved_waitpipe & ~0x01u);
    nop2();
    PM_ACT_CFG0 |= 0x08u;  /* clk_spc enable, active */
    PM_STBY_CFG0 |= 0x08u; /* clk_spc enable, standby */

    uint8_t sign = 0, magnitude = 0;
    int ok = spc_get_temp(&sign, &magnitude) == 0 &&
             spc_get_temp(&sign, &magnitude) == 0; /* keep 2nd */
    /* app1 row first (stock app_switch order), then app2. */
    if (ok)
        ok = spc_rewrite_row(app1_row, SPC_ROW_APP1_METADATA,
                             sign, magnitude) == 0;
    if (ok)
        ok = spc_rewrite_row(app2_row, SPC_ROW_APP2_METADATA,
                             sign, magnitude) == 0;
    if (ok) {
        CACHE_CC_CTL |= 0x04u; /* flush instruction cache */
        nop2();
        nop2();
        ok = FLASH_APP1_ACTIVE == 1u && FLASH_APP2_ACTIVE == 0u;
    }

    PANTHER_WAITPIPE = saved_waitpipe;
    nop2();
    irq_restore(primask);

    if (!ok) {
        blink_error();
        return; /* stay in the bridge; see recovery note above */
    }
    USB_USBIO_CR1 = 0x00; /* detach, as the long-press path does */
    RESET_CR2 |= 0x01u;   /* software reset into app1 */
    for (;;) {}
}
