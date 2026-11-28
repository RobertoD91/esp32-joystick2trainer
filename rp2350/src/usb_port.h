// SPDX-License-Identifier: MIT
// Low-level access to the PIO USB root port (TinyUSB HCD layer), kept in C: hcd.h's inline
// helpers use designated initialisers that C++ warns about.
#ifndef J2T_USB_PORT_H
#define J2T_USB_PORT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The USB-A port's lines are not idle at SE0: something (or the board's R13 pull-up) is there.
bool j2t_usb_port_occupied(void);
/// Make TinyUSB forget every device on the port, as if it had been unplugged. Also aborts and
/// frees what a failed enumeration left behind at address 0.
void j2t_usb_port_remove(void);
/// Make TinyUSB enumerate the port again (bus reset, then the usual enumeration).
void j2t_usb_port_attach(void);
/// PIO USB start-of-frame counter (advanced by core 1's 1 ms SOF interrupt; any core may read).
uint32_t j2t_usb_frame_number(void);
/// Addresses above this are hubs (TinyUSB numbers hubs after the devices).
uint8_t j2t_usb_max_device_addr(void);
/// Address of the hub a device is attached to, 0 when it is directly on the port.
uint8_t j2t_usb_hub_addr(uint8_t daddr);

#ifdef __cplusplus
}
#endif

#endif  // J2T_USB_PORT_H
