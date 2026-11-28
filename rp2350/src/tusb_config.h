// SPDX-License-Identifier: MIT
// TinyUSB configuration: CDC console device on the native USB (USB-C, root port 0) and HID
// host on the PIO USB port (USB-A, root port 1, GPIO12/13).
#ifndef J2T_TUSB_CONFIG_H
#define J2T_TUSB_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_TUD_RHPORT 0
#define BOARD_TUH_RHPORT 1

#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG 0
#endif

// ------------------------------------------------------------------------- device (console)
#define CFG_TUD_ENABLED 1
#define CFG_TUD_MAX_SPEED OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE 64

#define CFG_TUD_CDC 1
#define CFG_TUD_CDC_RX_BUFSIZE 256
#define CFG_TUD_CDC_TX_BUFSIZE 1024
#define CFG_TUD_CDC_EP_BUFSIZE 64

// --------------------------------------------------------------------------- host (joystick)
#define CFG_TUH_ENABLED 1
#define CFG_TUH_MAX_SPEED OPT_MODE_FULL_SPEED
#define CFG_TUH_RPI_PIO_USB 1

// Configuration and HID report descriptors are read into this buffer during enumeration.
// TinyUSB skips report descriptors that do not fit (the device then cannot be used): the
// SideWinder Force Feedback 2 has a 1343-byte descriptor, other force feedback devices more.
#define CFG_TUH_ENUMERATION_BUFSIZE 4096

// A hub between the board and the joystick is supported.
#define CFG_TUH_HUB 1
#define CFG_TUH_DEVICE_MAX (CFG_TUH_HUB ? 4 : 1)
#define CFG_TUH_HID (3 * CFG_TUH_DEVICE_MAX)
#define CFG_TUH_HID_EPIN_BUFSIZE 64
#define CFG_TUH_HID_EPOUT_BUFSIZE 64

#ifdef __cplusplus
}
#endif

#endif  // J2T_TUSB_CONFIG_H
