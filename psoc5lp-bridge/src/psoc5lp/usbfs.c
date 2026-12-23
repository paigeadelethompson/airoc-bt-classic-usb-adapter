/* PSoC 5LP USBFS device driver, register-level, polled.
 *
 * Bluetooth HCI class (H2): EP0 control (HCI commands as class
 * OUT requests), EP1 interrupt IN events, EP2 bulk OUT ACL,
 * EP3 bulk IN ACL, EP4 iso OUT / EP5 iso IN SCO (alt settings
 * 1-5, MPS 9/17/25/33/49).  Manual memory mode (USB_ARB_CFG=0),
 * CPU copies through USB_ARB_RWn_DR; 512 B endpoint SRAM
 * partitioned EP1 64 @0, EP2 64 @64, EP3 64 @128, EP4 64 @192,
 * EP5 64 @256.
 *
 * Polled, no interrupts: usb_hci_task() is called every main-loop
 * iteration.  That avoids IDMUX/NVIC routing uncertainty in a
 * bare-metal image with no Creator fitter config; bus reset is
 * detected because hardware clears USB_CR0.usb_enable on reset.
 * Endpoint completion is detected from USB_SIE_EP_INT_SR plus the
 * SIE mode auto-transition (ACK_IN->NAK_IN, ACK_OUT->NAK_OUT).
 *
 * Register/bit definitions: Registers TRM 001-82120, Arch TRM
 * 001-78426 ch.24.  Hardware-unverified: never enumerated on a
 * real board yet.  Suspend/resume is not implemented (no SOF
 * tracking); ng_ubt/btusb do not require it for basic operation,
 * but a host suspend will leave the device unresponsive until
 * bus reset.  Iso SCO: buffers are reloaded/drained once per
 * SOF frame number change; missed frames drop audio (iso has no
 * retry).  FreeBSD ng_ubt iso support is documented broken, so
 * SCO is best-effort for Linux btusb.
 */
#include "bridge.h"
#include "psoc5lp_pins.h"
#include "psoc5lp_regs.h"
#include <string.h>

#define EP_EVT 1
#define EP_ACL_OUT 2
#define EP_ACL_IN 3
#define EP_SCO_OUT 4
#define EP_SCO_IN 5
static const uint16_t ep_slot[9] = {0, 0, 64, 128, 192, 256, 320, 384, 448};
static const uint8_t sco_mps[6] = {0, 9, 17, 25, 33, 49};

static bool configured;
static uint8_t config_value;
static uint8_t alt_setting; /* interface 1 */
static uint8_t ep_toggle[9];
static bool ep_halted[9];
static bool attached;

/* IN transfer state (EP1/EP3 chunked, EP5 single iso packet) */
typedef struct {
    bool busy;
    bool armed;
    uint8_t type;
    uint16_t len, off;
    uint8_t buf[BRIDGE_MAX_PACKET];
} in_xfer_t;
static in_xfer_t in_evt, in_acl, in_sco;

/* OUT reassembly: ACL (EP2) and SCO (EP4) */
static uint8_t acl_buf[BRIDGE_MAX_PACKET];
static uint16_t acl_have, acl_want;
static uint8_t sco_buf[64];
static bool sco_out_armed;

/* EP0 control state */
enum ep0_state { EP0_IDLE, EP0_IN_DATA, EP0_OUT_DATA, EP0_STATUS_IN,
                 EP0_STATUS_OUT, EP0_STALLED };
static enum ep0_state ep0_state;
static const uint8_t *ep0_in_ptr;
static uint8_t ep0_in_buf[64];
static uint16_t ep0_in_len, ep0_in_off, ep0_in_wlen;
static uint8_t ep0_toggle;
static uint8_t ep0_out_buf[BRIDGE_MAX_PACKET];
static uint16_t ep0_out_have, ep0_out_want;
static uint8_t ep0_out_type; /* H4 type to deliver, 0 = discard */
static int pending_address; /* -1 none, else apply after status IN */

static void ep_set_wa_ra(int ep, uint16_t off) {
    USB_ARB_WA(ep) = (uint8_t)off;
    USB_ARB_WA_MSB(ep) = (uint8_t)(off >> 8);
    USB_ARB_RA(ep) = (uint8_t)off;
    USB_ARB_RA_MSB(ep) = (uint8_t)(off >> 8);
}

static void ep_arm_in(int ep, const uint8_t *data, uint16_t len, bool iso) {
    ep_set_wa_ra(ep, ep_slot[ep]);
    for (uint16_t i = 0; i < len; i++) USB_ARB_DR(ep) = data[i];
    ep_set_wa_ra(ep, ep_slot[ep]);
    USB_SIE_CNT0(ep) = (uint8_t)((iso ? 0 : (ep_toggle[ep] << 7)) | (len >> 8));
    USB_SIE_CNT1(ep) = (uint8_t)len;
    USB_SIE_CR0(ep) = iso ? EP_MODE_ISO_IN : EP_MODE_ACK_IN;
}

static void ep_arm_out(int ep, uint16_t maxlen, bool iso) {
    ep_set_wa_ra(ep, ep_slot[ep]);
    USB_SIE_CNT0(ep) = (uint8_t)((iso ? 0 : (ep_toggle[ep] << 7)) | (maxlen >> 8));
    USB_SIE_CNT1(ep) = (uint8_t)maxlen;
    USB_SIE_CR0(ep) = iso ? EP_MODE_ISO_OUT : EP_MODE_ACK_OUT;
}

static uint16_t ep_out_len(int ep, bool *valid, uint8_t *toggle) {
    uint8_t cnt0 = USB_SIE_CNT0(ep);
    uint16_t n = (uint16_t)(((cnt0 & 0x07) << 8) | USB_SIE_CNT1(ep));
    *valid = (cnt0 & 0x40) != 0;
    *toggle = (uint8_t)(cnt0 >> 7);
    return n >= 2 ? (uint16_t)(n - 2) : 0; /* minus CRC */
}

static void ep_read_out(int ep, uint8_t *dst, uint16_t len) {
    ep_set_wa_ra(ep, ep_slot[ep]);
    for (uint16_t i = 0; i < len; i++) dst[i] = USB_ARB_DR(ep);
}

static void endpoints_reset(void) {
    for (int ep = 1; ep <= 8; ep++) {
        USB_SIE_CR0(ep) = EP_MODE_DISABLE;
        ep_toggle[ep] = 0;
        ep_halted[ep] = false;
    }
    in_evt.busy = in_acl.busy = in_sco.busy = false;
    in_evt.armed = in_acl.armed = in_sco.armed = false;
    acl_have = acl_want = 0;
    sco_out_armed = false;
    configured = false;
    config_value = 0;
    alt_setting = 0;
}

static void apply_configuration(uint8_t cfg) {
    endpoints_reset();
    config_value = cfg;
    configured = cfg != 0;
    if (!configured) return;
    USB_SIE_CR0(EP_EVT) = EP_MODE_NAK_IN;
    USB_SIE_CR0(EP_ACL_IN) = EP_MODE_NAK_IN;
    ep_arm_out(EP_ACL_OUT, 64, false);
    /* iso EPs stay disabled until SET_INTERFACE alt > 0 */
}

static void bus_reset(void) {
    endpoints_reset();
    ep0_state = EP0_IDLE;
    pending_address = -1;
    USB_SIE_EP_INT_SR = 0x00; /* W0C: clear all */
    USB_EP0_CR = EP_MODE_NAK_INOUT;
    USB_CR0 = 0x80; /* usb_enable, address 0 (HW cleared both) */
    bridge_usb_reset();
}

void usb_hci_init(void) {
    /* Clocks set up in board_init().  Power/pad sequence mirrors
     * Creator USBFS Init (generated USBFS_1.c in reference project):
     * PM_ACT/STBY en_fsusb, core clock, pad power-down, iomode=USB,
     * ref enable + settle, INP_DIS clear, pads on, pull-up allowed. */
    PM_ACT_CFG5 |= 0x01;
    REG8(0x400043b5u) |= 0x01; /* PM_STBY_CFG5 en_fsusb */
    USB_USB_CLK_EN = 0x01; /* csr_clk_en */
    USB_CR1 = 0x03; /* enable_lock + reg_enable: VDDD is the raw
                     * 5 V VDDUSB rail on CYW9BTM2BASE2 (EVB guides
                     * 002-36452/002-35512 power architecture; stock
                     * design DWR CYDEV_VDDD=5.0, USBFS_Start with
                     * USBFS_DWR_VDDD_OPERATION = 5 V operation,
                     * internal regulator enabled) */
    USB_USBIO_CR0 &= (uint8_t)~0x80; /* manual TX off */
    PM_USB_CR0 &= (uint8_t)~0x06; /* pads down, pull-up off */
    USB_USBIO_CR1 &= (uint8_t)~0x20; /* iomode = USB */
    PM_USB_CR0 |= 0x01; /* ref_en */
    for (volatile int i = 0; i < 4000; i++) {} /* >40 us settle */
    PRT_INP_DIS(15) &= (uint8_t)~0xc0; /* D+/D- receivers on */
    PM_USB_CR0 |= 0x02; /* pads enabled */
    for (volatile int i = 0; i < 200; i++) {} /* >2 us */
    PM_USB_CR0 |= 0x04; /* pull-up allowed */
    USB_ARB_CFG = 0x00; /* manual memory, no DMA */
    for (int ep = 1; ep <= 8; ep++) {
        USB_ARB_CFG_EP(ep) = 0x0c; /* reset_ptr + crc_bypass */
        USB_ARB_SR_EP(ep) = 0x00;
        USB_ARB_INT_EN_EP(ep) = 0x00;
    }
    USB_ARB_INT_EN = 0x00;
    USB_SIE_EP_INT_EN = 0x1f; /* EP1-5 (polled, but SR only sets
                               * for enabled sources on some revs) */
    USB_SIE_EP_INT_SR = 0x00;
    endpoints_reset();
    ep0_state = EP0_IDLE;
    pending_address = -1;
    attached = false;
    USB_EP0_CR = EP_MODE_NAK_INOUT;
    USB_CR0 = 0x80;
    /* Attach is deferred to usb_hci_task() VBUS check. */
    USB_USBIO_CR1 = 0x00; /* iomode=0 (USB), usbpuen=0 detached */
}

bool usb_hci_ready(void) { return configured; }

static in_xfer_t *in_for_type(uint8_t type, int *ep) {
    if (type == H4_EVT) { *ep = EP_EVT; return &in_evt; }
    if (type == H4_ACL) { *ep = EP_ACL_IN; return &in_acl; }
    if (type == H4_SCO) { *ep = EP_SCO_IN; return &in_sco; }
    return NULL;
}

bool usb_hci_send(uint8_t type, const uint8_t *data, uint16_t len) {
    int ep;
    in_xfer_t *x = in_for_type(type, &ep);
    if (!x || !configured || x->busy || len > BRIDGE_MAX_PACKET) return false;
    if (type == H4_SCO && alt_setting == 0) return false;
    memcpy(x->buf, data, len);
    x->len = len;
    x->off = 0;
    x->type = type;
    x->busy = true;
    x->armed = false;
    return true;
}

static void in_task(in_xfer_t *x, int ep, uint16_t mps, bool iso) {
    if (!x->busy) return;
    if (!x->armed) {
        uint16_t chunk = (uint16_t)(x->len - x->off);
        if (chunk > mps) chunk = mps;
        /* zero-length packet terminates exact-multiple transfers */
        ep_arm_in(ep, x->buf + x->off, chunk, iso);
        x->off = (uint16_t)(x->off + chunk);
        x->armed = true;
        if (iso) { /* no ACK; done at next frame reload */
            x->busy = false;
            x->armed = false;
            bridge_usb_tx_done(x->type);
        }
        return;
    }
    uint8_t cr0 = USB_SIE_CR0(ep);
    if ((cr0 & 0x0f) == EP_MODE_NAK_IN) { /* ACKed, auto-transition */
        ep_toggle[ep] ^= 1;
        x->armed = false;
        if (x->off >= x->len) {
            /* exact MPS multiple needs a ZLP unless len==0 sent */
            if (x->len && (x->len % mps) == 0 && x->off == x->len) {
                x->off = (uint16_t)(x->len + 1); /* mark ZLP pending */
                ep_arm_in(ep, x->buf, 0, false);
                x->armed = true;
                return;
            }
            x->busy = false;
            bridge_usb_tx_done(x->type);
        }
    } else if (cr0 & EP_CR_ERR) {
        /* No ACK: HW retransmits same buffer/toggle; just clear
         * by rewriting mode (also clears err/acked status). */
        USB_SIE_CR0(ep) = EP_MODE_ACK_IN;
    }
}

static void acl_out_task(void) {
    if (!configured) return;
    uint8_t sr = USB_SIE_EP_INT_SR;
    if (!(sr & (1u << (EP_ACL_OUT - 1)))) return;
    USB_SIE_EP_INT_SR = (uint8_t)~(1u << (EP_ACL_OUT - 1));
    bool valid;
    uint8_t toggle;
    uint16_t len = ep_out_len(EP_ACL_OUT, &valid, &toggle);
    if (valid && len <= 64 && toggle == ep_toggle[EP_ACL_OUT]) {
        ep_toggle[EP_ACL_OUT] ^= 1;
        uint8_t pkt[64];
        ep_read_out(EP_ACL_OUT, pkt, len);
        uint16_t off = 0;
        while (off < len) {
            if (acl_want == 0) {
                if (len - off < 4) break; /* runt; drop */
                acl_want = (uint16_t)(4 + (pkt[off + 2] | (pkt[off + 3] << 8)));
                if (acl_want > BRIDGE_MAX_PACKET) { acl_want = 0; break; }
                acl_have = 0;
            }
            uint16_t take = (uint16_t)(acl_want - acl_have);
            if (take > len - off) take = (uint16_t)(len - off);
            memcpy(acl_buf + acl_have, pkt + off, take);
            acl_have = (uint16_t)(acl_have + take);
            off = (uint16_t)(off + take);
            if (acl_have >= acl_want) {
                bridge_usb_rx(H4_ACL, acl_buf, acl_want);
                acl_want = 0;
                acl_have = 0;
            }
        }
    }
    if (!ep_halted[EP_ACL_OUT]) ep_arm_out(EP_ACL_OUT, 64, false);
}

static uint16_t last_frame;
static void sco_task(void) {
    if (!configured || alt_setting == 0) return;
    uint16_t frame = (uint16_t)(USB_SOF0 | ((USB_SOF1 & 0x07) << 8));
    if (frame == last_frame) return;
    last_frame = frame;
    /* Drain iso OUT packet received last frame, if any.  Iso has
     * no handshake; count register holds received bytes + CRC. */
    if (sco_out_armed) {
        bool valid;
        uint8_t toggle;
        uint16_t len = ep_out_len(EP_SCO_OUT, &valid, &toggle);
        if (valid && len >= 3 && len <= sco_mps[alt_setting]) {
            ep_read_out(EP_SCO_OUT, sco_buf, len);
            bridge_usb_rx(H4_SCO, sco_buf, len);
        }
    }
    ep_arm_out(EP_SCO_OUT, sco_mps[alt_setting], true);
    sco_out_armed = true;
    in_task(&in_sco, EP_SCO_IN, sco_mps[alt_setting], true);
}

/* ---- EP0 ---- */
static void ep0_arm_in_chunk(void) {
    uint16_t remain = (uint16_t)(ep0_in_len - ep0_in_off);
    uint16_t chunk = remain > 8 ? 8 : remain;
    for (uint16_t i = 0; i < chunk; i++) USB_EP0_DR(i) = ep0_in_ptr[ep0_in_off + i];
    USB_EP0_CNT = (uint8_t)((ep0_toggle << 7) | chunk);
    ep0_in_off = (uint16_t)(ep0_in_off + chunk);
    USB_EP0_CR = EP_MODE_ACK_IN_STATUS_OUT;
}

static void ep0_start_in(const uint8_t *data, uint16_t len, uint16_t wlen) {
    ep0_in_ptr = data;
    ep0_in_len = len > wlen ? wlen : len;
    ep0_in_wlen = wlen;
    ep0_in_off = 0;
    ep0_toggle = 1; /* first data packet DATA1 */
    ep0_state = EP0_IN_DATA;
    ep0_arm_in_chunk();
}

static void ep0_status_in(void) {
    USB_EP0_CNT = 0x80; /* DATA1, zero length */
    ep0_state = EP0_STATUS_IN;
    USB_EP0_CR = EP_MODE_STATUS_IN;
}

static void ep0_stall(void) {
    ep0_state = EP0_STALLED;
    USB_EP0_CR = EP_MODE_STALL_INOUT;
}

static const uint8_t *string_descriptor(uint8_t idx, uint16_t *len) {
    extern const uint8_t bridge_string0[], bridge_string1[],
        bridge_string2[], bridge_string3[];
    extern const uint16_t bridge_string0_len, bridge_string1_len,
        bridge_string2_len, bridge_string3_len;
    switch (idx) {
    case 0: *len = bridge_string0_len; return bridge_string0;
    case 1: *len = bridge_string1_len; return bridge_string1;
    case 2: *len = bridge_string2_len; return bridge_string2;
    case 3: *len = bridge_string3_len; return bridge_string3;
    default: return NULL;
    }
}

static void ep0_setup(const uint8_t *s) {
    uint8_t bm = s[0], req = s[1];
    uint16_t wValue = (uint16_t)(s[2] | (s[3] << 8));
    uint16_t wIndex = (uint16_t)(s[4] | (s[5] << 8));
    uint16_t wLength = (uint16_t)(s[6] | (s[7] << 8));
    pending_address = -1;

    if (bm == 0x20 && req == 0x00) {
        /* HCI command, class OUT, no recipient bits (H2 spec) */
        if (wLength == 0 || wLength > BRIDGE_MAX_PACKET) { ep0_stall(); return; }
        ep0_out_have = 0;
        ep0_out_want = wLength;
        ep0_out_type = H4_CMD;
        ep0_toggle = 1;
        ep0_state = EP0_OUT_DATA;
        USB_EP0_CNT = 0x88; /* DATA1 expected, 8 max */
        USB_EP0_CR = EP_MODE_ACK_OUT_STATUS_IN;
        return;
    }
    if ((bm & 0x60) != 0) { ep0_stall(); return; } /* not standard */

    switch (req) {
    case 0x06: { /* GET_DESCRIPTOR */
        uint8_t type = (uint8_t)(wValue >> 8), idx = (uint8_t)wValue;
        if (type == 1 && idx == 0)
            ep0_start_in(bridge_device_descriptor, 18, wLength);
        else if (type == 2 && idx == 0)
            ep0_start_in(bridge_config_descriptor,
                         bridge_config_descriptor_len, wLength);
        else if (type == 3) {
            uint16_t len;
            const uint8_t *str = string_descriptor(idx, &len);
            if (str) ep0_start_in(str, len, wLength);
            else ep0_stall();
        } else ep0_stall();
        break;
    }
    case 0x05: /* SET_ADDRESS: apply after status stage ACK */
        if (wValue > 127) { ep0_stall(); break; }
        pending_address = (int)wValue;
        ep0_status_in();
        break;
    case 0x09: /* SET_CONFIGURATION */
        if (wValue > 1) { ep0_stall(); break; }
        apply_configuration((uint8_t)wValue);
        ep0_status_in();
        break;
    case 0x08: /* GET_CONFIGURATION */
        ep0_in_buf[0] = config_value;
        ep0_start_in(ep0_in_buf, 1, wLength);
        break;
    case 0x0a: /* GET_INTERFACE */
        ep0_in_buf[0] = (wIndex == 1) ? alt_setting : 0;
        ep0_start_in(ep0_in_buf, 1, wLength);
        break;
    case 0x0b: /* SET_INTERFACE */
        if (wIndex == 0 && wValue == 0) {
            ep_toggle[EP_EVT] = ep_toggle[EP_ACL_OUT] = ep_toggle[EP_ACL_IN] = 0;
            ep0_status_in();
        } else if (wIndex == 1 && wValue <= 5) {
            alt_setting = (uint8_t)wValue;
            ep_toggle[EP_SCO_OUT] = ep_toggle[EP_SCO_IN] = 0;
            sco_out_armed = false;
            if (alt_setting == 0) {
                USB_SIE_CR0(EP_SCO_OUT) = EP_MODE_DISABLE;
                USB_SIE_CR0(EP_SCO_IN) = EP_MODE_DISABLE;
            }
            ep0_status_in();
        } else ep0_stall();
        break;
    case 0x00: { /* GET_STATUS */
        uint16_t status = 0;
        if ((bm & 0x1f) == 2) { /* endpoint */
            int ep = wIndex & 0x0f;
            if (ep >= 1 && ep <= 8 && ep_halted[ep]) status = 1;
        }
        ep0_in_buf[0] = (uint8_t)status;
        ep0_in_buf[1] = (uint8_t)(status >> 8);
        ep0_start_in(ep0_in_buf, 2, wLength);
        break;
    }
    case 0x01: /* CLEAR_FEATURE */
    case 0x03: { /* SET_FEATURE */
        if (wValue == 0 && (bm & 0x1f) == 2) { /* ENDPOINT_HALT */
            int ep = wIndex & 0x0f;
            bool in = (wIndex & 0x80) != 0;
            if (ep < 1 || ep > 8) { ep0_stall(); break; }
            if (req == 0x03) {
                ep_halted[ep] = true;
                USB_SIE_CR0(ep) = (uint8_t)(EP_CR_STALL |
                    (in ? EP_MODE_ACK_IN : EP_MODE_ACK_OUT));
            } else {
                ep_halted[ep] = false;
                ep_toggle[ep] = 0;
                if (ep == EP_ACL_OUT && configured)
                    ep_arm_out(ep, 64, false);
                else
                    USB_SIE_CR0(ep) = in ? EP_MODE_NAK_IN : EP_MODE_NAK_OUT;
            }
            ep0_status_in();
        } else ep0_stall();
        break;
    }
    default:
        ep0_stall();
        break;
    }
}

static void ep0_task(void) {
    uint8_t cr = USB_EP0_CR; /* read unlocks EP0 regs */
    if (cr & EP0_CR_SETUP) {
        uint8_t setup[8];
        for (int i = 0; i < 8; i++) setup[i] = USB_EP0_DR(i);
        ep0_setup(setup);
        return;
    }
    if (!(cr & (EP0_CR_IN | EP0_CR_OUT | EP0_CR_ACKED))) return;
    switch (ep0_state) {
    case EP0_IN_DATA:
        if (cr & EP0_CR_IN) {
            ep0_toggle ^= 1;
            if (ep0_in_off < ep0_in_len) {
                ep0_arm_in_chunk();
            } else if (ep0_in_len == ep0_in_wlen ||
                       (ep0_in_len % 8) != 0 || ep0_in_len == 0) {
                ep0_state = EP0_STATUS_OUT;
                USB_EP0_CNT = 0x80;
                USB_EP0_CR = EP_MODE_STATUS_OUT;
            } else {
                /* exact 8-multiple short of wLength: ZLP */
                USB_EP0_CNT = (uint8_t)(ep0_toggle << 7);
                ep0_in_len = 0;
                ep0_in_off = 0;
                USB_EP0_CR = EP_MODE_ACK_IN_STATUS_OUT;
            }
        }
        break;
    case EP0_OUT_DATA:
        if (cr & EP0_CR_OUT) {
            uint8_t cnt = USB_EP0_CNT;
            uint16_t n = (cnt & 0x0f) >= 2 ? (uint16_t)((cnt & 0x0f) - 2) : 0;
            if ((cnt & 0x40) && ((cnt >> 7) == ep0_toggle)) {
                ep0_toggle ^= 1;
                if (n > ep0_out_want - ep0_out_have)
                    n = (uint16_t)(ep0_out_want - ep0_out_have);
                for (uint16_t i = 0; i < n; i++)
                    ep0_out_buf[ep0_out_have + i] = USB_EP0_DR(i);
                ep0_out_have = (uint16_t)(ep0_out_have + n);
            }
            if (ep0_out_have >= ep0_out_want) {
                if (ep0_out_type)
                    bridge_usb_rx(ep0_out_type, ep0_out_buf, ep0_out_want);
                ep0_status_in();
            } else {
                USB_EP0_CNT = (uint8_t)((ep0_toggle << 7) | 8);
                USB_EP0_CR = EP_MODE_ACK_OUT_STATUS_IN;
            }
        }
        break;
    case EP0_STATUS_IN:
        if (cr & EP0_CR_IN) {
            if (pending_address >= 0) {
                USB_CR0 = (uint8_t)(0x80 | pending_address);
                pending_address = -1;
            }
            ep0_state = EP0_IDLE;
            USB_EP0_CR = EP_MODE_NAK_INOUT;
        }
        break;
    case EP0_STATUS_OUT:
        if (cr & EP0_CR_OUT) {
            ep0_state = EP0_IDLE;
            USB_EP0_CR = EP_MODE_NAK_INOUT;
        }
        break;
    default:
        break;
    }
}

void usb_hci_task(void) {
    bool vbus = pin_read(PIN_VBUS_PORT, PIN_VBUS_BIT) != 0;
    if (vbus && !attached) {
        attached = true;
        bus_reset();
        USB_USBIO_CR1 = 0x04; /* iomode=0, usbpuen=1: attach */
    } else if (!vbus && attached) {
        attached = false;
        USB_USBIO_CR1 = 0x00;
        endpoints_reset();
        bridge_usb_reset();
    }
    if (!attached) return;
    if (!(USB_CR0 & 0x80)) bus_reset(); /* HW cleared it: bus reset */
    ep0_task();
    acl_out_task();
    in_task(&in_evt, EP_EVT, 64, false);
    in_task(&in_acl, EP_ACL_IN, 64, false);
    sco_task();
    /* clear SIE SR bits for IN EPs we serviced by mode readback */
    uint8_t sr = USB_SIE_EP_INT_SR;
    if (sr) USB_SIE_EP_INT_SR = (uint8_t)~(sr & 0x15); /* EP1,3,5 */
}
