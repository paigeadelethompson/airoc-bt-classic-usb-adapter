/* Bluetooth Classic (+LE) USB adapter -- controller-only firmware.
 *
 * CYW20819/CYW20820 have no native USB device peripheral.  On the
 * eval boards the USB connector goes to a USB-UART bridge (KitProg3)
 * wired to the chip's HCI UART, so "USB adapter" here means: the
 * host sees a USB serial port, and over it the chip speaks standard
 * Bluetooth HCI (H4 transport) at HCI_UART_DEFAULT_BAUD (3 Mbaud,
 * set by the builder).  BlueZ btattach turns that into hciN, a
 * normal BR/EDR + LE adapter.  See ../README.md.
 *
 * How controller mode works on these parts (Infineon community /
 * AN226546 firmware architecture): the Bluetooth controller and ROM
 * patches live in the DS image this build produces; a BTSDK
 * application normally also runs the embedded host stack.  For
 * controller-only mode the application must do nothing -- no
 * wiced_bt_stack_init(), no transport init -- so the ROM controller
 * owns the HCI UART.  CTS must be high when RST_N de-asserts or the
 * chip enters autobaud download (recovery) mode instead; that is
 * the strap the uploader uses in reverse for flashing.
 *
 * Deliberately empty.  Do not add stack/profile code here; profiles
 * (SPP, A2DP, HID, ...) run on the host stack, which is the point
 * of an adapter.
 */
#include "sparcommon.h"

APPLICATION_START()
{
    /* Controller-only: patches are loaded by the boot/DS machinery,
     * HCI is served by ROM.  Nothing to initialize. */
}
