# PSoC 5LP USB HCI bridge

The EVB's USB connector goes to U12, a PSoC 5LP
(CY8C5868LTI-LP039) running the stock KitProg3 programmer
firmware — not to the CYW20819/CYW20820, which have no USB
device peripheral. This firmware replaces the stock KitProg3
application (bootloader stays) so the PSoC 5LP presents a USB
Bluetooth HCI class device (e0/01/01) to the host and speaks
H4 over the HCI UART at 3 Mbaud 8N1 RTS/CTS to the AIROC ROM
controller:

    ng_ubt / btusb <-> USB HCI <-> PSoC 5LP bridge <-> H4 UART
        <-> CYW20819 / CYW20820 (both EVBs, same baseboard)

Build: `pio run -d psoc5lp-bridge` (platform-airoc,
board=psoc5lp; envs psoc5lp-cyw20819, psoc5lp-cyw20820).
Until platform-airoc with the psoc5lp board is pushed, the
GitHub platform URL in platformio.ini will not resolve the
board; build against a local platform checkout
(`platform = symlink:///.../platform-airoc`) in a scratch copy.

## Honest state (2026-12-23)

Implemented, builds both envs, host tests pass. **Hardware
unverified: never flashed, never enumerated.** Do not claim
otherwise.

- USBFS device, register-level, polled (`src/psoc5lp/usbfs.c`):
  EP0 control (GET_DESCRIPTOR device/config/string,
  SET_ADDRESS deferred to status ACK, SET/GET_CONFIGURATION,
  GET/SET_INTERFACE, GET_STATUS, CLEAR/SET_FEATURE halt,
  HCI commands as class OUT requests), EP1 interrupt IN
  events, EP2 bulk OUT ACL with H4 reassembly, EP3 bulk IN
  ACL chunked at 64 B with ZLP on exact multiples, EP4/EP5
  iso SCO alt ladder 1-5 (MPS 9/17/25/33/49), frame-paced.
  Manual memory mode, CPU copies via arbiter DR. Polled
  because IDMUX/NVIC routing without a Creator fitter config
  is unverified; bus reset detected via hardware clearing
  USB_CR0.usb_enable. Suspend/resume not implemented.
  FreeBSD ng_ubt iso/SCO is documented broken; SCO is
  best-effort for Linux btusb.
- UDB UART (`src/psoc5lp/uart.c`): PSoC 5LP has no fixed
  UART. Replays a decoded Creator fitter configuration
  (jobaek/CY8CKIT-059-Examples UART_Exam, Creator 4.4,
  8N1 8x oversample, 4-byte HW FIFOs, UDB08-11): zero config
  ranges, 128-byte UDB08 block, 277 sparse writes
  (`uart_cfg.h`), runtime FIFO/status working registers.
  Generated config values are Cypress Creator output; check
  licensing before redistributing. Software RTS/CTS on
  GPIOs (CTS P15.5 gated before TX FIFO writes, RTS P1.6
  from RX ring + bridge queue backpressure).
- Pin swap: example routes RX=P12.6/TX=P12.7, EVB HCI UART
  is TX=P12.6/RX=P12.7. Five byte changes derived from
  Creator .route files + decoded config.hex of five designs
  and Arch TRM 19.3.5 (OUT_SEL1, DBL_SYNC_IN, two DSI13 HC
  switches, DSIINP2). The DSIINP2 bit is inferred from the
  pin-pair pattern, not directly observed; if RX is dead on
  hardware, try DSIINP2=0x0c first. No Creator build with
  swapped pins exists to diff against.
- Clocks (`main.c`): IMO 24 MHz + doubler (FASTCLK_IMO_CR
  0x52, factory USB trim), USB clock IMO2X 48 MHz with IMO
  locking, PLL P=24 Q=7 -> 72 MHz master (fout=IMO*P/(Q+1)),
  DCFG0 24 MHz UART clock. PLL lock failure falls back to
  24 MHz IMO master. IMO accuracy is marginal at 3 Mbaud
  until USB locking trims it after enumeration.
- Bridge core (`src/common/bridge.c`): H4 parser with
  resync, packet queues, CTS-high strap + AIROC reset pulse
  at startup, SCO dropped when alt setting 0 (no head-of-
  line blocking), ISO/CMD from UART dropped.
- Mode button SW5 long-press (>2 s): detach + SYSRESETREQ
  while held; stock bootloader samples the button at entry
  (>100 ms low) and stays in bootloader mode for restore.
  Keep holding until the status LED blinks.

## Pins (sourced)

Every port.bit from the stock KitProg3 firmware design file
(Infineon/KitProg3 `KitProg3.cydsn/KitProg3.cydwr` alias +
Port Format), cross-checked against CYW920820M2EVB-01 guide
002-35512 Table 23 and CYW920819M2EVB-01 guide 002-36452.
Full table with aliases in the platform pin definition
`builder/pins/psoc5lp_cyw9btm2base2.json` (platform-airoc);
the builder generates `psoc5lp_pins.h` into the build dir at
build time (override with `custom_psoc5lp_pins = <pins.json>`
in platformio.ini). No hand-written pin header in this repo.
HCI TX P12.6, RX P12.7, RTS P1.6, CTS P15.5; RST_N P12.4;
SWDIO P12.2, SWCLK P12.3; SW5 P1.2; LEDs D15 P1.3, D16
P1.5, D5 P1.4; USB D+ P15.6, D- P15.7, VBUS sense P1.7.
Resolved from stock sources: VDDD is the raw 5 V VDDUSB rail
(EVB guides 002-36452/002-35512 power architecture; stock
KitProg3.cydwr CYDEV_VDDD=5.0), so USB_CR1=0x03
(enable_lock + reg_enable, 5 V operation).  VBUS sense P1.7
high = VBUS present (stock USBFS_VBusPresent usage).  LEDs
D15/D16 active-high, open-drain-high drive (stock
bridgesInterface.c/led.c: Write(1)=ON); D5 status LED
logic-level 1=on, last hop through UDB shift-register logic
not text-verifiable.  Unverified: baseboard schematic is
not published, so level translator (U7/U8) routing and
PUART RTS routing are not schematic-checked.

## Flashing / restore / brick risk

Target is only the PSoC 5LP already on the EVB.  No separate
PSoC board and no external programmer: flash and restore go
through the EVB's own USB bootloader (fw-loader), exactly like a
stock KitProg3 firmware update.

Bootloadable placement is now sourced and implemented.  From
the stock image (kp-firmware/kitprog3.cyacd, Infineon
fw-loader package; header 2E1270690000): CY8C5868 flash is
256 KiB = 1024 rows x 256 B (4 arrays x 256), each .cyacd row
carries 256 B data + 32 B ECC.  Stock bootloader occupies rows
0-49; the app1 slot is rows 50-535 (0x3200-0x217FF, 486 rows =
0x1E600 B, dual-app layout with app2 slot rows 536-1021 and
metadata rows 1022/1023).  Metadata is the last 64 B of flash
(0x3FFC0): app checksum (two's complement 8-bit sum), start
routine address, last bootloader row (49), app length.
`custom_psoc5lp_app_offset=0x3200` /
`custom_psoc5lp_app_max_len=0x1E600` in platformio.ini link
the bridge into the app1 slot (vector table at 0x3200, VTOR
set in Reset_Handler); the platform's `make_cyacd.py`
(platform-airoc `builder/psoc5lp/`, invoked by the framework
post-build; this repo carries no build scripts) emits only app
rows + metadata row 1023 and refuses images overlapping the
bootloader, exceeding the slot, or lacking a sane vector
table.  Verified mechanically against the stock image (both
envs: rows 50-82 + 1023, checksum/start/length fields check
out).  Still hardware-unverified: never flashed, never
enumerated; whether fw-loader accepts the image (app ID /
version fields are zeroed; stock active flag is likewise 0
in the .cyacd and set by fw-loader/bootloader) is untested.
Note the stock image is dual-app: app2 (DAPLink, vector at
0x19800, metadata row 1022) shares the bootloadable area;
our .cyacd writes only app1 rows + metadata row 1023, so
app2 stays intact unless the bridge image grows past
0x19800.

- Back up the stock kitprog3.cyacd (fw-loader kp-firmware)
  before any flash, and verify bootloader entry on your
  board first: hold SW5 at plug-in/reset, amber LED blinks.
- Restore: bootloader mode + `fw-loader --update-kp3` with
  the stock image, through the EVB's own USB.
- Bootloader overwrite = brick with no recovery path in this
  workflow.  That is why the platform's make_cyacd.py refuses
out-of-slot
  images; do not bypass it.
- While bridge firmware is loaded, stock programmer
  functions are gone: no USB-UART (HCI or PUART), no
  CMSIS-DAP/SWD, no fw-loader mode switching. Flash the
  AIROC controller firmware before converting, or be ready
  to restore first.
