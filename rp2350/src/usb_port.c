// SPDX-License-Identifier: MIT
#include "usb_port.h"

#include "host/hcd.h"
#include "tusb.h"

bool j2t_usb_port_occupied(void) {
    return hcd_port_connect_status(BOARD_TUH_RHPORT);
}

void j2t_usb_port_remove(void) {
    // Every enumeration opens endpoint 0 of address 0 in Pico-PIO-USB's endpoint pool and only
    // frees it once SET_ADDRESS succeeds. 0.7.3 reuses an entry that is still open (0.6.1
    // leaked one per attempt), but the stale entry keeps the old device's speed settings. So:
    // abort a control transfer still pending on address 0 and free its endpoints here.
    tuh_edpt_abort_xfer(0, 0);
    hcd_device_close(BOARD_TUH_RHPORT, 0);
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

uint8_t j2t_usb_max_device_addr(void) {
    return CFG_TUH_DEVICE_MAX;
}

uint32_t j2t_usb_frame_number(void) {
    return hcd_frame_number(BOARD_TUH_RHPORT);
}
