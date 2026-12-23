#include "bridge.h"
#include <string.h>

/* Packet queues.  Single-threaded poll loop on both targets, so no
 * locking; USB callbacks run from tud_task() in the same loop. */
#define Q_DEPTH 8
typedef struct {
  uint8_t type;
  uint16_t len;
  uint8_t data[BRIDGE_MAX_PACKET];
} packet_t;
typedef struct {
  packet_t pkt[Q_DEPTH];
  uint8_t head, tail, count;
} queue_t;

static queue_t q_to_uart; /* host -> AIROC */
static queue_t q_to_usb;  /* AIROC -> host */
static uint16_t uart_tx_off; /* bytes of head packet already sent, incl H4 */
static bool usb_in_busy[6];

static bool q_push(queue_t *q, uint8_t type, const uint8_t *data, uint16_t len) {
  if (q->count >= Q_DEPTH || len > BRIDGE_MAX_PACKET) return false;
  packet_t *p = &q->pkt[q->tail];
  p->type = type;
  p->len = len;
  memcpy(p->data, data, len);
  q->tail = (q->tail + 1) % Q_DEPTH;
  q->count++;
  return true;
}
static packet_t *q_head(queue_t *q) { return q->count ? &q->pkt[q->head] : NULL; }
static void q_pop(queue_t *q) {
  if (!q->count) return;
  q->head = (q->head + 1) % Q_DEPTH;
  q->count--;
}

bool bridge_usb_rx(uint8_t h4_type, const uint8_t *data, uint16_t len) {
  return q_push(&q_to_uart, h4_type, data, len);
}
void bridge_usb_tx_done(uint8_t h4_type) {
  if (h4_type < 6) usb_in_busy[h4_type] = false;
}

/* H4 parser for AIROC -> host stream. */
static struct {
  uint8_t type;
  uint16_t len; /* payload length once known */
  uint16_t pos;
  uint8_t buf[BRIDGE_MAX_PACKET];
} rx;

static int h4_header_len(uint8_t type) {
  switch (type) {
    case H4_CMD: return 3;
    case H4_ACL: return 4;
    case H4_SCO: return 3;
    case H4_EVT: return 2;
    case H4_ISO: return 4;
    default: return -1;
  }
}
static uint16_t h4_payload_len(uint8_t type, const uint8_t *h) {
  switch (type) {
    case H4_CMD: return h[2];
    case H4_ACL: return (uint16_t)(h[2] | (h[3] << 8));
    case H4_SCO: return h[2];
    case H4_EVT: return h[1];
    case H4_ISO: return (uint16_t)(h[2] | ((h[3] & 0x3f) << 8));
    default: return 0;
  }
}

static void uart_rx_byte(uint8_t b) {
  if (rx.type == 0) {
    if (h4_header_len(b) < 0) return; /* resync: drop garbage */
    rx.type = b;
    rx.pos = 0;
    rx.len = 0;
    return;
  }
  if (rx.pos >= BRIDGE_MAX_PACKET) { rx.type = 0; return; }
  rx.buf[rx.pos++] = b;
  int hdr = h4_header_len(rx.type);
  if (rx.pos == hdr) {
    uint16_t payload = h4_payload_len(rx.type, rx.buf);
    if (hdr + payload > BRIDGE_MAX_PACKET) { rx.type = 0; return; }
    rx.len = (uint16_t)(hdr + payload);
  }
  if (rx.len && rx.pos >= rx.len) {
    if (rx.type != H4_ISO && rx.type != H4_CMD)
      q_push(&q_to_usb, rx.type, rx.buf, rx.len); /* ng_ubt: no ISO */
    rx.type = 0;
  }
}

static void airoc_reset_sequence(void) {
  /* CTS (our RTS) must be HIGH as RST_N de-asserts for HCI mode;
   * low straps autobaud download/recovery instead. */
  bool recovery = board_recovery_requested();
  board_uart_rts(!recovery);
  board_airoc_reset(true);
  uint32_t t = board_millis();
  while (board_millis() - t < 20) usb_hci_task();
  board_airoc_reset(false);
  t = board_millis();
  while (board_millis() - t < 20) usb_hci_task();
  board_uart_rts(false); /* ready: flow control takes over */
  rx.type = 0;
}

void bridge_init(void) {
  memset(&q_to_uart, 0, sizeof(q_to_uart));
  memset(&q_to_usb, 0, sizeof(q_to_usb));
  memset(usb_in_busy, 0, sizeof(usb_in_busy));
  rx.type = 0;
  airoc_reset_sequence();
}

void bridge_task(void) {
  /* UART -> USB */
  int c;
  int budget = 4096;
  while (budget-- > 0 && (c = board_uart_read_byte()) >= 0) uart_rx_byte((uint8_t)c);
  /* Backpressure: stop AIROC sending when our queue is nearly full. */
  board_uart_rts(q_to_usb.count >= Q_DEPTH - 2);

  packet_t *p;
  while ((p = q_head(&q_to_usb)) != NULL) {
    if (p->type < 6 && usb_in_busy[p->type]) break;
    if (!usb_hci_send(p->type, p->data, p->len)) {
      /* SCO with alt setting 0 (or unconfigured) can never be
       * delivered; drop it instead of head-of-line blocking. */
      if (p->type == H4_SCO) { q_pop(&q_to_usb); continue; }
      break;
    }
    if (p->type < 6) usb_in_busy[p->type] = true;
    q_pop(&q_to_usb);
  }

  /* USB -> UART, byte at a time as the UART drains. */
  while ((p = q_head(&q_to_uart)) != NULL) {
    while (board_uart_write_ready()) {
      if (uart_tx_off == 0) {
        board_uart_write_byte(p->type);
        uart_tx_off = 1;
      } else if (uart_tx_off - 1 < p->len) {
        board_uart_write_byte(p->data[uart_tx_off - 1]);
        uart_tx_off++;
      } else {
        break;
      }
    }
    if (uart_tx_off - 1 >= p->len) {
      q_pop(&q_to_uart);
      uart_tx_off = 0;
    } else {
      break;
    }
  }
  board_led(usb_hci_ready());
}

void bridge_usb_reset(void){memset(&q_to_usb,0,sizeof q_to_usb);memset(usb_in_busy,0,sizeof usb_in_busy);rx.type=0;}
