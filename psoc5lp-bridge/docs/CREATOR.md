# Creator notes (historical)
Bridge builds with PlatformIO now: pio run -d psoc5lp-bridge
(platform-airoc board=psoc5lp, framework=psoc5lp, own startup/
linker/HAL). Creator Generated_Source/CyComponentLibrary are not
in the Infineon/KitProg3 repo (only 4 generated files checked
in; no cyfitter_cfg.c, no config.hex), so no Creator workflow
and the stock fitter blob cannot be extracted. The UDB UART
config replayed in src/psoc5lp/uart_cfg.h comes from a decoded
public Creator example instead; see docs/PSOC5LP.md. Restore:
stock KitProg3.cyacd backup first, mode-button bootloader,
fw-loader --update-kp3 stock, through the EVB's own USB
bootloader (no separate PSoC board/programmer). Bootloader
overwrite = brick with no recovery in this workflow;
The platform's make_cyacd.py (platform-airoc
builder/psoc5lp/) refuses out-of-slot images; build tooling
and pin mapping live in platform-airoc, not in this repo.
