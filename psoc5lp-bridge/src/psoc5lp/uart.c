/* UDB UART for the AIROC HCI UART: 3 Mbaud 8N1, software RTS/CTS.
 *
 * PSoC 5LP has no fixed UART.  A Creator UART is 4 UDBs (RX
 * shifter/bit-counter, RX status, TX bit-clock datapath, TX
 * shifter/status) plus PLD state machines and DSI routing; the
 * PLD/DSI encodings are not hand-authorable from the TRM in any
 * practical sense, so this replays a decoded Creator fitter
 * configuration verbatim:
 *
 *   Source: jobaek/CY8CKIT-059-Examples UART_Exam (Creator 4.4),
 *   full-duplex 8N1, 8x oversampling, 4-byte HW FIFOs, no HW flow
 *   control, UDB08-11, clock DCFG0.  Decoded from the generated
 *   config.hex ECC tables: zero config ranges, copy 128-byte
 *   UDB08 block to 0x40011800, apply 277 sparse writes
 *   (uart_cfg.h).  Generated config values are Cypress
 *   Creator output; check licensing before redistributing.
 *
 * Pin difference: the example routes RX=P12.6/TX=P12.7; the EVB
 * HCI UART is TX=P12.6/RX=P12.7 (psoc5lp_pins.h).  The pin-swap
 * adjustment to the PRTDSI/DSI writes is applied in uart_init()
 * below; see docs/PSOC5LP.md for exactly what changed and how
 * certain it is.  Hardware unverified.
 *
 * Runtime registers (bank B1 working regs, striped):
 *   TX FIFO  UDB11 F0  0x4000654b    RX FIFO UDB08 F0 0x40006548
 *   TX status UDB11 ST 0x4000656b: b0 complete b1 empty
 *                                  b2 full b3 not-full
 *   RX status UDB09 ST 0x40006569: b3 stop-err b4 overrun
 *                                  b5 not-empty
 * Init: UDB10 D0=6 (bit center), D1=71; MSK preloads are in the
 * blob; ACTL enables 0x40006598|=0x20, 0x40006599|=0x10,
 * 0x4000659b|=0x10.
 *
 * Clock: DCFG0 = 24 MHz (set in main.c clock_init: 72 MHz
 * master /3, or 24 MHz IMO bypass) = 3 Mbaud * 8x oversample.
 *
 * Flow control is software: CTS (P15.5, from AIROC RTS) checked
 * before each TX FIFO write; RTS (P1.6, to AIROC CTS) driven
 * from RX ring level OR bridge queue backpressure.  RTS high =
 * strap/not-ready, low = ready.  At 3 Mbaud a byte arrives
 * every 3.33 us and the HW FIFO is 4 deep, so uart_rx_pump()
 * runs every main-loop pass and RTS deasserts with ring
 * headroom to spare.
 */
#include "bridge.h"
#include "psoc5lp_pins.h"
#include "psoc5lp_regs.h"
#include "uart_cfg.h"
#include <string.h>

#define UART_TX_F0 REG8(0x4000654bu)
#define UART_RX_F0 REG8(0x40006548u)
#define UART_TX_ST REG8(0x4000656bu)
#define UART_RX_ST REG8(0x40006569u)
#define TX_ST_NOT_FULL 0x08
#define RX_ST_NOT_EMPTY 0x20

#define RX_RING_SIZE 2048
static uint8_t rx_ring[RX_RING_SIZE];
static volatile uint16_t rx_head, rx_tail;
static bool rts_bridge_high = true; /* strap until bridge says ready */

static void rts_update(void) {
    uint16_t used = (uint16_t)(rx_head - rx_tail) & (RX_RING_SIZE - 1);
    bool ring_full = used > RX_RING_SIZE - 256;
    pin_write(PIN_HCI_RTS_PORT, PIN_HCI_RTS_BIT,
              rts_bridge_high || ring_full);
}

void board_uart_rts(bool high) {
    rts_bridge_high = high;
    rts_update();
}

void uart_rx_pump(void) {
    while (UART_RX_ST & RX_ST_NOT_EMPTY) {
        uint8_t b = UART_RX_F0;
        uint16_t next = (uint16_t)(rx_head + 1) & (RX_RING_SIZE - 1);
        if (next != rx_tail) {
            rx_ring[rx_head] = b;
            rx_head = next;
        }
        /* else drop: RTS should have stopped the peer long before */
    }
    rts_update();
}

int board_uart_read_byte(void) {
    uart_rx_pump();
    if (rx_head == rx_tail) return -1;
    uint8_t b = rx_ring[rx_tail];
    rx_tail = (uint16_t)(rx_tail + 1) & (RX_RING_SIZE - 1);
    return b;
}

bool board_uart_write_ready(void) {
    /* CTS low = AIROC ready to receive */
    if (pin_read(PIN_HCI_CTS_PORT, PIN_HCI_CTS_BIT)) return false;
    return (UART_TX_ST & TX_ST_NOT_FULL) != 0;
}

void board_uart_write_byte(uint8_t b) {
    UART_TX_F0 = b;
}

static void zero_range(uint32_t addr, uint32_t len) {
    volatile uint8_t *p = (volatile uint8_t *)addr;
    while (len--) *p++ = 0;
}

static void uart_pin_swap_adjust(void);

void uart_init(void) {
    /* Zero UDB/DSI config areas (sparse writes set non-zero
     * bytes only).  Ranges from the example's cyfitter_cfg.c,
     * minus its GPIO port blocks. */
    zero_range(0x40010000u, 4096); /* UCFG B0_P0 */
    zero_range(0x40011400u, 1024); /* B1_P2 */
    zero_range(0x40011880u, 896);  /* UDB09 + route + P5 pair */
    zero_range(0x40014000u, 2560); /* DSI0-9 */
    zero_range(0x40014c00u, 512);  /* DSI12/13 */
    zero_range(0x40015000u, 32);   /* BCTL0/1 */
    memcpy((void *)0x40011800u, udb08_block, 128);
    for (unsigned i = 0; i < sizeof(uart_cfg_writes) /
                               sizeof(uart_cfg_writes[0]); i++)
        REG8(uart_cfg_writes[i].addr) = uart_cfg_writes[i].val;
    /* Pin-swap adjustment: example TX=P12.7/RX=P12.6, EVB is
     * TX=P12.6/RX=P12.7.  Applied after blob replay; see
     * docs/PSOC5LP.md. */
    uart_pin_swap_adjust();
    /* Enable UDB array + routing */
    REG8(0x40015003u) |= 0x02; /* BCTL0_BANK_CTL */
    REG8(0x40015013u) |= 0x02; /* BCTL1_BANK_CTL */
    PM_ACT_CFG0 |= 0x40;
    PM_AVAIL_CR2 |= 0x10;
    /* Pins: TX P12.6 strong, DSI-driven (BYP), idle high;
     * RX P12.7 HiZ digital input. */
    pin_write(PIN_HCI_TX_PORT, PIN_HCI_TX_BIT, 1);
    pin_set_dm(PIN_HCI_TX_PORT, PIN_HCI_TX_BIT, DM_STRONG);
    PRT_BYP(PIN_HCI_TX_PORT) |= (uint8_t)(1u << PIN_HCI_TX_BIT);
    pin_set_dm(PIN_HCI_RX_PORT, PIN_HCI_RX_BIT, DM_HIZ_DIG);
    PRT_BYP(PIN_HCI_RX_PORT) &= (uint8_t)~(1u << PIN_HCI_RX_BIT);
    /* Datapath init + enables (mUART1_Init/Enable equivalents) */
    REG8(0x4000652au) = 6;  /* UDB10 D0 bit center */
    REG8(0x4000653au) = 71; /* UDB10 D1 */
    REG8(0x40006598u) |= 0x20; /* UDB08 ACTL counter enable */
    REG8(0x40006599u) |= 0x10; /* UDB09 ACTL int/status enable */
    REG8(0x4000659bu) |= 0x10; /* UDB11 ACTL int/status enable */
    rts_update();
}

/* Example blob routes TX->P12.7, RX<-P12.6.  EVB HCI UART is
 * TX=P12.6, RX=P12.7.  Five byte changes, derived from Creator
 * .route files + decoded config.hex of five independent designs
 * plus Arch TRM 19.3.5 port mux structure (docs/PSOC5LP.md):
 * TX fabric net is unchanged; the upper-nibble output mux can
 * drive pin6 with the same select value 2 (OUT_SEL1 bit6).
 * RX pin stub moves v16/v18 (pin6) -> v17/v19 (pin7) in DSI13:
 * HC switch (16,19)->(17,19), DBL_SYNC_IN follows RX pin, and
 * the PI input terminal bit moves bit3->bit2 (inferred from
 * pin-pair pattern; if RX is dead on hardware, try 0x0c here
 * first).  Not hardware-verified; no Creator build with swapped
 * pins exists to diff against. */
static void uart_pin_swap_adjust(void) {
    REG8(0x40005261u) = 0x40; /* PRT12_OUT_SEL1: pin6 select 2 */
    REG8(0x40005264u) = 0x80; /* PRT12_DBL_SYNC_IN: pin7 */
    REG8(0x40014d10u) = 0x00; /* DSI13 HC: disconnect pin6 stub */
    REG8(0x40014d14u) = 0x40; /* DSI13 HC: pin7 stub -> h19 */
    REG8(0x40014dc4u) = 0x04; /* DSI13 DSIINP2: pin7 terminal */
}
