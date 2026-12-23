# Bluetooth Classic USB adapter (controller-only)

Simply: turn a CYW20819/CYW20820 board into a Bluetooth Classic
(BR/EDR) + LE controller the host stack drives over HCI, like a
USB dongle.  Profiles (SPP, A2DP, HID, PAN, ...) run on the host.

## The honest USB situation

**CYW20819, CYW20820 and CYW20829 have no native USB device
peripheral.**  None of them can present a standard USB Bluetooth
HCI class device (class e0/01/01, H2 transport) to a host, and no
firmware can change that:

- 20819/20820: serial interfaces are HCI UART, PUART, I2C, SPI,
  PCM.  The USB connector on the EVBs goes to a USB-UART bridge
  (PSoC 5LP), not to the Bluetooth chip.
- 20829: LE-only (no Classic at all), SCBs are UART/I2C/SPI, no
  USB block in the datasheet.  It would also need the separate
  PDL framework, which this platform does not have yet.
- 55572/55513/55913/43012: Bluetooth host interface is HS-UART
  (or shared SDIO); no USB HCI either.

The AIROC part that *does* native USB HCI is the **CYW20704**
(Bluetooth 5.0 + EDR, USB 2.0 full-speed, "USB dongles" is a listed
application; Laird BT850/BT851 modules/adapters are built on it).
It is a ROM controller part: there is no public BTSDK
baselib/BSP for it in Infineon's GitHub, so there is no firmware
sample to build here — a 20704 dongle already enumerates as a
standard HCI adapter out of the box, patch RAM (.hcd) aside.

So this sample is the closest thing the preferred chips can do:
controller-only firmware speaking standard HCI H4 over the HCI
UART, which on an EVB reaches the host through the PSoC 5LP
USB-serial bridge.

## Build / flash

```sh
pio run -e cyw20819
pio run -e cyw20819 -t upload
pio run -d psoc5lp-bridge   # PSoC 5LP USB HCI bridge, both EVBs
# or -e cyw20820
```

The application (`src/main.c`) is deliberately empty: no embedded
host stack init.  The DS image loads the ROM patches and the ROM
controller owns the HCI UART.  This is Infineon's documented
controller-only mode (empty BTSDK app; AN226546 firmware
architecture).

## Host setup

Strap: **CTS must be high when RST_N de-asserts**, otherwise the
chip enters autobaud download/recovery mode instead of HCI mode.
On the EVB that means: don't hold Recovery, and don't let the
host hold RTS asserted across a reset.  HCI baud is the app
configuration baud, 3 Mbaud (`HCI_UART_DEFAULT_BAUD`, set by the
builder), 8N1 with RTS/CTS flow control.

### Linux (works today)

```sh
sudo btattach -B /dev/ttyUSB0 -S 3000000 -P h4
bluetoothctl   # adapter appears as hciN, BR/EDR + LE
```

(Use whichever tty the PSoC 5LP HCI UART enumerates as; the other
port is PUART/debug.)

### FreeBSD (the gap)

FreeBSD's HCI-UART transport, `ng_h4`, was **removed in FreeBSD
14.0**, so HCI over a USB-serial tty is not supported on a current
FreeBSD host.  What FreeBSD does drive is a standard USB
Bluetooth HCI class device via `ng_ubt` (H2 transport: HCI
commands on control endpoint, events on interrupt-in, ACL on
bulk, SCO on isochronous — note ng_ubt's isochronous/SCO support
is documented broken, so voice profiles won't work even then).

To use a 20819/20820 as a FreeBSD adapter you therefore need one
of:

1. **A CYW20704-based dongle/module** (e.g. Laird BT851): native
   USB HCI class, ng_ubt attaches directly:
   ```sh
   kldload ng_ubt
   hccontrol -n ubt0hci read_bd_addr   # node name per dmesg
   service bluetooth start ubt0
   ```
   (Exact node naming per `dmesg`/`ngctl list` on your system;
   not verified here — no such hardware in the test VM.)
2. **The PSoC 5LP USB HCI bridge in this repo** (`psoc5lp-bridge/`):
   reprogram the EVB's own USB chip (PSoC 5LP) to present
   USB HCI class (e0/01/01) to the host and speak H4 over UART at
   3 Mbaud to the 20819/20820, with CTS/reset strap control. Together
   with the controller firmware above, that is the USB adapter:
   host ng_ubt/btusb <-> PSoC 5LP USB HCI bridge <-> H4 UART <-> 20819/20820.
   Build: `pio run -d psoc5lp-bridge` (platform-airoc,
   board=psoc5lp, envs psoc5lp-cyw20819 + psoc5lp-cyw20820; both
   EVBs share CYW9BTM2BASE2 baseboard, PSoC 5LP CY8C5868LTI-LP039
   U12, SW5, HCI/PUART LEDs - Infineon 002-35512 for 20820 kit).
   Honest state 2026-12-23: USBFS device and UDB UART are
   implemented register-level (no stubs), pio run succeeds both
   envs, host tests pass - but hardware unverified: never
   flashed, never enumerated. Bootloadable placement is sourced
   from the stock kitprog3.cyacd (bootloader rows 0-49, app1
   slot rows 50-535 at 0x3200, metadata last 64 B of flash) and
   implemented: the bridge links at 0x3200 and the platform's
   make_cyacd.py (platform-airoc builder/psoc5lp/) refuses
   out-of-slot images. Build tooling and pin mapping live in
   platform-airoc, not here: .cyacd generation is
   builder/psoc5lp/make_cyacd.py, and psoc5lp_pins.h is generated
   at build time from builder/pins/psoc5lp_cyw9btm2base2.json
   (override per project with custom_psoc5lp_pins). This repo is
   firmware sources + platformio.ini + docs only. Target is only the PSoC 5LP on
   the EVB; flash/restore via the EVB's own USB bootloader
   (fw-loader), no separate PSoC board. Details,
   pin sources, and remaining unknowns: psoc5lp-bridge/docs/
   PSOC5LP.md. Back up stock KitProg3.cyacd before any flash;
   restore via mode-button bootloader + fw-loader --update-kp3.
3. Linux host as above.

## Limitations

- Not a USB device; the host sees a USB serial port.  No USB
  descriptors are faked.
- BD_ADDR comes from the image (`DLConfigBD_ADDRBase`, per-device
  default in the builder; override with `custom_airoc_bdaddr`).
  Two adapters flashed with the default will collide.
- SCO/voice over HCI UART needs PCM/I2S wiring for audio data;
  HCI alone gives you ACL/LE.
- Hardware-unverified: builds for cyw20819 and cyw20820 verified
  2026-12-23 (download HEX produced); controller mode, CTS strap
  and btattach not yet tested on a real board.
