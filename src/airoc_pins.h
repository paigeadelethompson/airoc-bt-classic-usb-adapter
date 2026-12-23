/* Project pin definitions (optional, documented).
 *
 * The BSP package (TARGET_CYW920819M2EVB-01 / ...820...) provides
 * wiced_platform.h with the EVB pin map; the builder force-includes
 * this file (custom_airoc_pins, default src/airoc_pins.h) before
 * application sources so a custom board can override pin assignments
 * in one place.  Delete/rename it if you use the stock EVB map only.
 *
 * SWD debug pins are NOT set here: they come from the device table
 * (CY_PLATFORM_SWDCK/SWDIO, P02/P03 on 20819/20820) because the ROM/
 * baselib muxes them under ENABLE_DEBUG.
 */
#ifndef AIROC_PINS_H
#define AIROC_PINS_H

/* Example overrides (uncomment for custom hardware):
 * #define WICED_GPIO_PIN_LED1   WICED_P26
 * #define WICED_GPIO_PIN_BUTTON WICED_P00
 */

#endif
