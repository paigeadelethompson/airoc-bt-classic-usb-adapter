/* USB Bluetooth HCI class (H2) descriptors, raw bytes.
 * Interface 0 e0/01/01: EP1 interrupt IN events, EP2 bulk OUT ACL,
 * EP3 bulk IN ACL. Interface 1 e0/01/01 alt0 none, alt1 EP4 iso OUT
 * SCO, EP5 iso IN SCO (49B). HCI commands on EP0 class request
 * bmRequestType=0x20 bRequest=0. In PSoC Creator these exact bytes
 * go in USBFS component descriptor config; see docs/CREATOR.md. */
#include "bridge.h"
const uint8_t bridge_device_descriptor[18] = {
 18,1,0x00,0x02,0xE0,0x01,0x01,8,
 (uint8_t)BRIDGE_USB_VID,(uint8_t)(BRIDGE_USB_VID>>8),
 (uint8_t)BRIDGE_USB_PID,(uint8_t)(BRIDGE_USB_PID>>8),
 0x00,0x01,1,2,3,1};
const uint8_t bridge_config_descriptor[] = {
 9,2,163,0,2,1,0,0x80,250,            /* config, 163 bytes */
 9,4,0,0,3,0xE0,0x01,0x01,0,           /* if0 HCI */
 7,5,0x81,3,64,0,1,                    /* EP1 int IN */
 7,5,0x02,2,64,0,0,                    /* EP2 bulk OUT */
 7,5,0x83,2,64,0,0,                    /* EP3 bulk IN */
 9,4,1,0,0,0xE0,0x01,0x01,0,           /* if1 alt0 */
 9,4,1,1,2,0xE0,0x01,0x01,0, 7,5,0x04,1,9,0,1, 7,5,0x85,1,9,0,1,
 9,4,1,2,2,0xE0,0x01,0x01,0, 7,5,0x04,1,17,0,1, 7,5,0x85,1,17,0,1,
 9,4,1,3,2,0xE0,0x01,0x01,0, 7,5,0x04,1,25,0,1, 7,5,0x85,1,25,0,1,
 9,4,1,4,2,0xE0,0x01,0x01,0, 7,5,0x04,1,33,0,1, 7,5,0x85,1,33,0,1,
 9,4,1,5,2,0xE0,0x01,0x01,0, 7,5,0x04,1,49,0,1, 7,5,0x85,1,49,0,1,
};
const uint16_t bridge_config_descriptor_len = sizeof(bridge_config_descriptor);

/* String descriptors: 0=langid en-US, 1=manufacturer, 2=product,
 * 3=serial.  VID/PID are pid.codes test IDs (bridge.h). */
const uint8_t bridge_string0[] = {4, 3, 0x09, 0x04};
const uint16_t bridge_string0_len = sizeof(bridge_string0);
const uint8_t bridge_string1[] = {20,3,112,0,97,0,105,0,103,0,101,0,46,0,98,0,105,0,111,0};
const uint16_t bridge_string1_len = sizeof(bridge_string1);
const uint8_t bridge_string2[] = {64,3,65,0,73,0,82,0,79,0,67,0,32,0,85,0,83,0,66,0,32,0,72,0,67,0,73,0,32,0,98,0,114,0,105,0,100,0,103,0,101,0,32,0,40,0,80,0,83,0,111,0,67,0,32,0,53,0,76,0,80,0,41,0};
const uint16_t bridge_string2_len = sizeof(bridge_string2);
const uint8_t bridge_string3[] = {24,3,50,0,48,0,56,0,49,0,57,0,47,0,50,0,48,0,56,0,50,0,48,0};
const uint16_t bridge_string3_len = sizeof(bridge_string3);
