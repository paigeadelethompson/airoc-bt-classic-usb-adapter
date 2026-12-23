#pragma once
/* PSoC 5LP (CY8C5868LTI-LP039, U12) wiring on CYW920819M2EVB-01 and
 * CYW920820M2EVB-01 (same CYW9BTM2BASE2 baseboard).
 *
 * Source for every port.bit: stock KitProg3 programmer firmware design
 * file, Infineon/KitProg3 repo KitProg3.cydsn/KitProg3.cydwr
 * (DWRInstGuidMapping/Pin alias names + Pin2 "Port Format" port,bit),
 * cross-checked against CYW920820M2EVB-01 user guide 002-35512
 * Table 23 (BT_UART_RX->U12.20=P12.6, BT_UART_TX->U12.21=P12.7,
 * RST_N->U12.3=P12.4) and 002-36452 for the 20819 kit.  HCI vs PUART
 * assignment: bridgesInterface.c uart[2] entry 0 is UART_Bridge with
 * the HCI LED, entry 1 is UART_Bridge_2 with the peripheral LED.
 * Directions are from the PSoC's perspective.  Board-level routing
 * through level translators U7/U8 and switches is not in either user
 * guide (no baseboard schematic published); PUART RTS routing is
 * explicitly ambiguous in the guides and is not used by this bridge.
 */

/* HCI UART (primary, UART_Bridge in stock firmware) */
#define PIN_HCI_TX_PORT 12 /* Pin_UART_Tx: PSoC -> AIROC HCI RX */
#define PIN_HCI_TX_BIT 6
#define PIN_HCI_RX_PORT 12 /* Pin_UART_Rx: AIROC HCI TX -> PSoC */
#define PIN_HCI_RX_BIT 7
#define PIN_HCI_RTS_PORT 1 /* UART_RTS: PSoC -> AIROC CTS (strap/flow) */
#define PIN_HCI_RTS_BIT 6
#define PIN_HCI_CTS_PORT 15 /* UART_CTS: AIROC RTS -> PSoC */
#define PIN_HCI_CTS_BIT 5

/* Peripheral UART (secondary, UART_Bridge_2; not used by bridge,
 * documented so nobody reassigns these pins by accident) */
#define PIN_PUART_TX_PORT 0 /* UART_TX_2 */
#define PIN_PUART_TX_BIT 3
#define PIN_PUART_RX_PORT 3 /* UART_RX_2 */
#define PIN_PUART_RX_BIT 0
#define PIN_PUART_RTS_PORT 0 /* UART_RTS_2 (routing unverified, see above) */
#define PIN_PUART_RTS_BIT 7
#define PIN_PUART_CTS_PORT 0 /* UART_CTS_2 */
#define PIN_PUART_CTS_BIT 1

/* AIROC reset + SWD (stock SWDXRES/TMS_SWDIO/TCLK_SWDCLK) */
#define PIN_RST_PORT 12 /* SWDXRES -> AIROC RST_N, active low */
#define PIN_RST_BIT 4
#define PIN_SWDIO_PORT 12
#define PIN_SWDIO_BIT 2
#define PIN_SWCLK_PORT 12
#define PIN_SWCLK_BIT 3

/* SW5 mode button (ModeButton), resistive pull-up, asserted low.
 * Bootloader design file agrees: Pin_SW1 = 1,2. */
#define PIN_MODE_PORT 1
#define PIN_MODE_BIT 2

/* LEDs: D15 white HCI activity = LED_Red alias, D16 purple PUART
 * activity = LED_Green alias, D5 yellow status = LED_Amber alias
 * (bridgesInterface.c Bridge_PrepareUartInterface + led.c).
 * Stock drive is open-drain-high, write 1 = on in code; physical
 * polarity is schematic-dependent and unverified. */
#define PIN_LED_HCI_PORT 1
#define PIN_LED_HCI_BIT 3
#define PIN_LED_PUART_PORT 1
#define PIN_LED_PUART_BIT 5
#define PIN_LED_STATUS_PORT 1
#define PIN_LED_STATUS_BIT 4

/* USB: fixed USBIO pins + VBUS sense */
#define PIN_USB_DP_PORT 15
#define PIN_USB_DP_BIT 6
#define PIN_USB_DM_PORT 15
#define PIN_USB_DM_BIT 7
#define PIN_VBUS_PORT 1
#define PIN_VBUS_BIT 7
