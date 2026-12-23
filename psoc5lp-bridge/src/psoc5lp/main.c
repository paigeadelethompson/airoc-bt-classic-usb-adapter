/* PSoC 5LP (CY8C5868LTI-LP039) USB HCI bridge for CYW20819 and
 * CYW20820 EVBs.  Replaces the stock KitProg3 programmer firmware
 * application; the stock bootloader stays and is the restore path
 * (hold SW5 through reset: bootloader sees ModeSwitchPin low
 * >100 ms at entry and waits for fw-loader --update-kp3).
 *
 * Clock plan (Creator ClockSetup sequences from reference
 * projects, values adapted):
 *   IMO 24 MHz (FASTCLK_IMO_CR=0x52: f_range=2, doubler on,
 *   usbclk_on) + IMO_TR1 from factory USB trim table
 *   0x4900010f; USB clock = IMO2X 48 MHz (CLKDIST_UCFG=0) with
 *   IMO locking (USB_CR1 enable_lock).
 *   PLL: fout = IMO * P/(Q+1); P=24 Q=7 -> 72 MHz master/bus.
 *   Charge pump CFG1 bits[6:4]=2 for >67 MHz (Arch TRM 14.3.5).
 *   If PLL lock fails, fall back to IMO 24 MHz master.
 *   DCFG0 (UART clock): source clk_sync_dig (CFG2=0x18),
 *   M=2 at 72 MHz / M=0 at 24 MHz -> 24 MHz = 3 Mbaud * 8x.
 *   ILO 100 kHz on (SLOWCLK_ILO_CR0=0x06) for bus-reset timing.
 * Entry state is not assumed: this runs both as bootloadable app
 * under the stock bootloader (clocks already configured by it)
 * and from reset defaults.
 */
#include "bridge.h"
#include "psoc5lp_pins.h"
#include "psoc5lp_regs.h"
#include <string.h>

void uart_init(void);
void uart_rx_pump(void);

#define SYST_CSR REG32(0xE000E010u)
#define SYST_RVR REG32(0xE000E014u)
#define SYST_CVR REG32(0xE000E018u)
#define SCB_AIRCR REG32(0xE000ED0cu)
static volatile uint32_t ms_ticks;
static uint32_t master_hz = 24000000u;
void SysTick_Handler(void) { ms_ticks++; }
uint32_t board_millis(void) { return ms_ticks; }

static void delay_cycles(uint32_t n) {
    while (n--) __asm volatile ("nop");
}

static void clock_init(void) {
    CLKDIST_DCFG_CFG0(0) = 0;
    CLKDIST_DCFG_CFG1(0) = 0;
    CLKDIST_DCFG_CFG2(0) = 0x18;
    SLOWCLK_ILO_CR0 = 0x06;
    FASTCLK_IMO_CR = 0x52;
    REG8(0x400046a1u) = REG8(0x4900010fu); /* IMO_TR1 <- USB trim */
    delay_cycles(2000);
    REG16(0x40004222u) = 0x0718u; /* PLL_P=24, PLL_Q=7 */
    REG16(0x40004220u) = 0x2251u; /* PLL_CFG0/1 */
    int locked = 0;
    for (int i = 0; i < 250 && !locked; i++) {
        delay_cycles(720);
        locked = FASTCLK_PLL_SR & 0x01;
    }
    if (locked) {
        REG16(0x40004004u) = 0x0100u; /* MSTR0=0, MSTR1=1 (PLL) */
        CLKDIST_MSTR0 = 0x07;
        CLKDIST_BCFG0 = 0x00;
        CLKDIST_BCFG2 = 0x48;
        CLKDIST_MSTR0 = 0x00;
        CLKDIST_UCFG = 0x00;
        REG8(0x40004001u) = 0x02; /* CLKDIST_LD */
        master_hz = 72000000u;
        CLKDIST_DCFG_CFG0(0) = 2; /* 72/3 = 24 MHz UART clock */
    } else {
        CLKDIST_UCFG = 0x00;
        master_hz = 24000000u;
        CLKDIST_DCFG_CFG0(0) = 0;
    }
    PM_ACT_CFG2 |= 0x01; /* enable DCFG0 */
}

static void gpio_init(void) {
    pin_set_dm(PIN_MODE_PORT, PIN_MODE_BIT, DM_RES_UP);
    pin_write(PIN_MODE_PORT, PIN_MODE_BIT, 1);
    pin_set_dm(PIN_VBUS_PORT, PIN_VBUS_BIT, DM_HIZ_DIG);
    pin_set_dm(PIN_LED_HCI_PORT, PIN_LED_HCI_BIT, DM_OD_HI);
    pin_write(PIN_LED_HCI_PORT, PIN_LED_HCI_BIT, 0);
    pin_set_dm(PIN_LED_STATUS_PORT, PIN_LED_STATUS_BIT, DM_OD_HI);
    pin_write(PIN_LED_STATUS_PORT, PIN_LED_STATUS_BIT, 0);
    pin_write(PIN_RST_PORT, PIN_RST_BIT, 0);
    pin_set_dm(PIN_RST_PORT, PIN_RST_BIT, DM_STRONG);
    pin_write(PIN_HCI_RTS_PORT, PIN_HCI_RTS_BIT, 1);
    pin_set_dm(PIN_HCI_RTS_PORT, PIN_HCI_RTS_BIT, DM_STRONG);
    pin_set_dm(PIN_HCI_CTS_PORT, PIN_HCI_CTS_BIT, DM_HIZ_DIG);
    pin_set_dm(PIN_SWDIO_PORT, PIN_SWDIO_BIT, DM_HIZ_DIG);
    pin_set_dm(PIN_SWCLK_PORT, PIN_SWCLK_BIT, DM_HIZ_DIG);
}

void board_led(bool on) {
    pin_write(PIN_LED_HCI_PORT, PIN_LED_HCI_BIT, on);
    pin_write(PIN_LED_STATUS_PORT, PIN_LED_STATUS_BIT, on);
}
bool board_recovery_requested(void) {
    return !pin_read(PIN_MODE_PORT, PIN_MODE_BIT);
}
void board_airoc_reset(bool asserted) {
    pin_write(PIN_RST_PORT, PIN_RST_BIT, !asserted);
}
/* board_uart_rts() is in uart.c: it combines the bridge queue
 * backpressure request with RX ring level. */

void board_init(void) {
    clock_init();
    gpio_init();
    uart_init();
    SYST_RVR = master_hz / 1000u - 1u;
    SYST_CVR = 0;
    SYST_CSR = 0x7;
}

int main(void) {
    board_init();
    usb_hci_init();
    bridge_init(); /* CTS strap high + AIROC reset pulse */
    uint32_t btn_since = 0;
    for (;;) {
        uart_rx_pump();
        usb_hci_task();
        bridge_task();
        /* Long-press SW5 (>2 s): reset while held.  The stock
         * bootloader samples ModeSwitchPin at entry; held
         * >100 ms it stays in bootloader mode for fw-loader
         * restore.  Keep holding until the status LED blinks. */
        if (board_recovery_requested()) {
            if (!btn_since) btn_since = board_millis() | 1u;
            if (board_millis() - btn_since > 2000u) {
                USB_USBIO_CR1 = 0x00; /* detach */
                SCB_AIRCR = 0x05fa0004u; /* SYSRESETREQ */
                for (;;) {}
            }
        } else {
            btn_since = 0;
        }
    }
}
