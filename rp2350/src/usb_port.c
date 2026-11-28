// SPDX-License-Identifier: MIT
#include "usb_port.h"

#include "host/hcd.h"
#include "tusb.h"

bool j2t_usb_port_occupied(void) {
    return hcd_port_connect_status(BOARD_TUH_RHPORT);
}

void j2t_usb_port_remove(void) {
    hcd_event_device_remove(BOARD_TUH_RHPORT, false);
}

void j2t_usb_port_attach(void) {
    hcd_event_device_attach(BOARD_TUH_RHPORT, false);
}

uint8_t j2t_usb_hub_addr(uint8_t daddr) {
    hcd_devtree_info_t info = {0};
    hcd_devtree_get_info(daddr, &info);
    return info.hub_addr;
}
