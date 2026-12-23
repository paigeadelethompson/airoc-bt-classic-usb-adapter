#pragma once
/* PSoC 5LP (CY8C58LP) register definitions used by the bridge.
 * Addresses: Registers TRM 001-82120 Rev *G, cross-checked against
 * Creator-generated cydevice_trm.h.  Architecture: Arch TRM
 * 001-78426 Rev *G (clocking ch.14, GPIO ch.19, UDB ch.21, USB ch.24).
 */
#include <stdint.h>

#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))

/* ---- GPIO ports: base 0x40005100 + 0x10*port (ports 0-6,12,15).
 * Byte offsets: DR0 PS1 DM0 2 DM1 3 DM2 4 SLW5 BYP6 BIE7 INP_DIS8 CTL9.
 * Drive mode DM[2:0] per pin (bit n of DM0/DM1/DM2): 0 HiZ-ana,
 * 1 HiZ-dig (input), 2 resistive pull-up, 3 pull-down, 4 OD-low,
 * 5 OD-high, 6 strong CMOS, 7 resistive up/down.  BYP bit = pin
 * driven/sensed by DSI instead of DR/PS. */
#define PRT_BASE(p) (0x40005100u + 0x10u * (p))
#define PRT_DR(p) REG8(PRT_BASE(p) + 0)
#define PRT_PS(p) REG8(PRT_BASE(p) + 1)
#define PRT_DM0(p) REG8(PRT_BASE(p) + 2)
#define PRT_DM1(p) REG8(PRT_BASE(p) + 3)
#define PRT_DM2(p) REG8(PRT_BASE(p) + 4)
#define PRT_SLW(p) REG8(PRT_BASE(p) + 5)
#define PRT_BYP(p) REG8(PRT_BASE(p) + 6)
#define PRT_BIE(p) REG8(PRT_BASE(p) + 7)
#define PRT_INP_DIS(p) REG8(PRT_BASE(p) + 8)
#define PRT_CTL(p) REG8(PRT_BASE(p) + 9)
/* PRTDSI pin<->DSI select: base 0x40005200 + 8*port */
#define PRTDSI_BASE(p) (0x40005200u + 8u * (p))

#define DM_HIZ_ANA 0
#define DM_HIZ_DIG 1
#define DM_RES_UP 2
#define DM_RES_DN 3
#define DM_OD_LO 4
#define DM_OD_HI 5
#define DM_STRONG 6
#define DM_RES_UPDN 7

static inline void pin_set_dm(int port, int bit, int dm) {
    uint8_t m = (uint8_t)(1u << bit);
    if (dm & 1) PRT_DM0(port) |= m; else PRT_DM0(port) &= (uint8_t)~m;
    if (dm & 2) PRT_DM1(port) |= m; else PRT_DM1(port) &= (uint8_t)~m;
    if (dm & 4) PRT_DM2(port) |= m; else PRT_DM2(port) &= (uint8_t)~m;
}
static inline void pin_write(int port, int bit, int v) {
    if (v) PRT_DR(port) |= (uint8_t)(1u << bit);
    else PRT_DR(port) &= (uint8_t)~(1u << bit);
}
static inline int pin_read(int port, int bit) {
    return (PRT_PS(port) >> bit) & 1u;
}

/* ---- Clocking ---- */
#define CLKDIST_CR REG8(0x40004000u)
#define CLKDIST_MSTR0 REG8(0x40004004u) /* master divider load */
#define CLKDIST_MSTR1 REG8(0x40004005u) /* [1:0] master source select */
#define CLKDIST_BCFG0 REG8(0x40004006u)
#define CLKDIST_BCFG1 REG8(0x40004007u)
#define CLKDIST_BCFG2 REG8(0x40004008u)
#define CLKDIST_UCFG REG8(0x40004009u) /* USB clock mux */
#define CLKDIST_DCFG_CFG0(n) REG8(0x40004080u + 4u * (n))
#define CLKDIST_DCFG_CFG1(n) REG8(0x40004081u + 4u * (n))
#define CLKDIST_DCFG_CFG2(n) REG8(0x40004082u + 4u * (n))
#define FASTCLK_IMO_CR REG8(0x40004200u)
#define FASTCLK_PLL_CFG0 REG8(0x40004220u)
#define FASTCLK_PLL_CFG1 REG8(0x40004221u)
#define FASTCLK_PLL_P REG8(0x40004222u)
#define FASTCLK_PLL_Q REG8(0x40004223u)
#define FASTCLK_PLL_SR REG8(0x40004225u)
#define SLOWCLK_ILO_CR0 REG8(0x40004300u)
#define PM_USB_CR0 REG8(0x40004394u)
#define PM_ACT_CFG0 REG8(0x400043a0u)
#define PM_ACT_CFG2 REG8(0x400043a2u)
#define PM_ACT_CFG5 REG8(0x400043a5u)
#define PM_AVAIL_CR2 REG8(0x400043c2u)

/* ---- USBFS: base 0x40006000, EP data SRAM 0x40006100 (512 B) ---- */
#define USB_BASE 0x40006000u
#define USB_EP0_DR(i) REG8(USB_BASE + (i))
#define USB_CR0 REG8(USB_BASE + 0x08) /* [7] usb_enable [6:0] address */
#define USB_CR1 REG8(USB_BASE + 0x09)
#define USB_SIE_EP_INT_EN REG8(USB_BASE + 0x0a)
#define USB_SIE_EP_INT_SR REG8(USB_BASE + 0x0b) /* W0C bits */
#define USB_USBIO_CR0 REG8(USB_BASE + 0x10)
#define USB_USBIO_CR1 REG8(USB_BASE + 0x12) /* [5] iomode [2] usbpuen */
#define USB_SOF0 REG8(USB_BASE + 0x18)
#define USB_SOF1 REG8(USB_BASE + 0x19)
#define USB_EP0_CR REG8(USB_BASE + 0x28)
#define USB_EP0_CNT REG8(USB_BASE + 0x29)
/* SIE EPn CNT0/CNT1/CR0 bases are irregular (see TRM map) */
static const uint16_t usb_sie_ep_off[9] = {
    0, 0x0c, 0x1c, 0x2c, 0x3c, 0x4c, 0x5c, 0x6c, 0x7c
};
#define USB_SIE_CNT0(ep) REG8(USB_BASE + usb_sie_ep_off[ep] + 0)
#define USB_SIE_CNT1(ep) REG8(USB_BASE + usb_sie_ep_off[ep] + 1)
#define USB_SIE_CR0(ep) REG8(USB_BASE + usb_sie_ep_off[ep] + 2)
/* Arbiter EPn block: 0x40006080 + (n-1)*0x10 */
#define USB_ARB_BASE(ep) (USB_BASE + 0x80u + (uint32_t)((ep) - 1) * 0x10u)
#define USB_ARB_CFG_EP(ep) REG8(USB_ARB_BASE(ep) + 0)
#define USB_ARB_INT_EN_EP(ep) REG8(USB_ARB_BASE(ep) + 1)
#define USB_ARB_SR_EP(ep) REG8(USB_ARB_BASE(ep) + 2)
#define USB_ARB_WA(ep) REG8(USB_ARB_BASE(ep) + 4)
#define USB_ARB_WA_MSB(ep) REG8(USB_ARB_BASE(ep) + 5)
#define USB_ARB_RA(ep) REG8(USB_ARB_BASE(ep) + 6)
#define USB_ARB_RA_MSB(ep) REG8(USB_ARB_BASE(ep) + 7)
#define USB_ARB_DR(ep) REG8(USB_ARB_BASE(ep) + 8)
#define USB_ARB_CFG REG8(USB_BASE + 0x9c)
#define USB_USB_CLK_EN REG8(USB_BASE + 0x9d)
#define USB_ARB_INT_EN REG8(USB_BASE + 0x9e)
#define USB_MEM(off) REG8(0x40006100u + (off))

/* SIE endpoint modes (Arch TRM Table 24-1) */
#define EP_MODE_DISABLE 0x0
#define EP_MODE_NAK_INOUT 0x1 /* EP0 idle: accept SETUP */
#define EP_MODE_STATUS_OUT 0x2
#define EP_MODE_STALL_INOUT 0x3
#define EP_MODE_ISO_OUT 0x5
#define EP_MODE_STATUS_IN 0x6
#define EP_MODE_ISO_IN 0x7
#define EP_MODE_NAK_OUT 0x8
#define EP_MODE_ACK_OUT 0x9 /* auto -> NAK_OUT after ACK */
#define EP_MODE_ACK_OUT_STATUS_IN 0xb
#define EP_MODE_NAK_IN 0xc
#define EP_MODE_ACK_IN 0xd /* auto -> NAK_IN after ACK */
#define EP_MODE_ACK_IN_STATUS_OUT 0xf
#define EP_CR_STALL 0x80
#define EP_CR_ERR 0x40
#define EP_CR_ACKED 0x10
#define EP0_CR_SETUP 0x80
#define EP0_CR_IN 0x40
#define EP0_CR_OUT 0x20
#define EP0_CR_ACKED 0x10

/* ---- SPC flash programming, cache, reset (Arch TRM ch.41/34,
 * Registers TRM).  Used by app_switch.c flip-back.  PM_ACT_CFG0
 * (above) and PM_STBY_CFG0 bit3 enable clk_spc. ---- */
#define SPC_CPU_DATA REG8(0x40004720u)
#define SPC_SR REG8(0x40004722u) /* [7:2] status [1] idle [0] data-ready */
#define SPC_SR_DATA_READY 0x01u
#define SPC_SR_IDLE 0x02u
#define PM_STBY_CFG0 REG8(0x400043b0u)
#define PANTHER_WAITPIPE REG8(0x40080004u) /* bit0: flash wait-pipe enable */
#define CACHE_CC_CTL REG8(0x40004800u) /* bit2: cache flush */
#define RESET_CR2 REG8(0x400046f6u) /* bit0: software reset */

/* ---- UDB working registers (bank B1 stripe) ---- */
#define UDB_B1(reg, n) REG8(0x40006500u + 0x10u * (reg) + (n))
/* reg indices: A0=0 A1=1 D0=2 D1=3 F0=4 F1=5 ST=6 CTL=7 MSK=8 ACTL=9 */
#define UDB_D0(n) UDB_B1(2, n)
#define UDB_D1(n) UDB_B1(3, n)
#define UDB_F0(n) UDB_B1(4, n)
#define UDB_ST(n) UDB_B1(6, n)
#define UDB_MSK(n) UDB_B1(8, n)
#define UDB_ACTL(n) UDB_B1(9, n)
