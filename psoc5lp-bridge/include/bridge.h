#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef BRIDGE_UART_BAUD
#define BRIDGE_UART_BAUD 3000000
#endif
#ifndef BRIDGE_USB_VID
#define BRIDGE_USB_VID 0x1209 /* pid.codes test VID; change for production */
#endif
#ifndef BRIDGE_USB_PID
#define BRIDGE_USB_PID 0x0001
#endif

/* H4 packet types */
#define H4_CMD 0x01
#define H4_ACL 0x02
#define H4_SCO 0x03
#define H4_EVT 0x04
#define H4_ISO 0x05

#define BRIDGE_MAX_PACKET 1030 /* ACL header 4 + 1021 data, rounded up */

/* Platform hooks implemented per target. */
void board_init(void);
uint32_t board_millis(void);
void board_led(bool on);
/* UART to the AIROC HCI UART. */
bool board_uart_write_ready(void);
void board_uart_write_byte(uint8_t b);
int board_uart_read_byte(void); /* -1 if none */
/* RTS output to AIROC CTS input: true = logic high (strap), false = ready. */
void board_uart_rts(bool high);
/* AIROC RST_N output, active low. */
void board_airoc_reset(bool asserted);
/* Optional recovery strap input: true if user requests download mode. */
bool board_recovery_requested(void);

/* Bridge core (src/common/bridge.c) */
void bridge_init(void);
void bridge_task(void);
/* Called by USB class driver: complete HCI packet from host (no H4 byte). */
bool bridge_usb_rx(uint8_t h4_type, const uint8_t *data, uint16_t len);
/* Called by USB class driver when an IN endpoint transfer completes. */
void bridge_usb_tx_done(uint8_t h4_type);
void bridge_usb_reset(void);

/* USB HCI class (src/common/usb_hci.c) */
void usb_hci_init(void);
void usb_hci_task(void);
bool usb_hci_send(uint8_t h4_type, const uint8_t *data, uint16_t len);
bool usb_hci_ready(void);
extern const uint8_t bridge_device_descriptor[18];
extern const uint8_t bridge_config_descriptor[];
extern const uint16_t bridge_config_descriptor_len;
