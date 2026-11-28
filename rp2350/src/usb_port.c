// SPDX-License-Identifier: MIT
#include "usb_port.h"

// tusb.h first: the internal headers below rely on its types.
#include "tusb.h"
// clang-format off
#include "host/hcd.h"
#include "host/usbh_pvt.h"
// clang-format on

bool j2t_usb_port_occupied(void) {
    return hcd_port_connect_status(BOARD_TUH_RHPORT);
}

void j2t_usb_port_remove(void) {
    // TinyUSB enumerates one device at a time (_dev0) and defers every other attach until that
    // enumeration ends. A REMOVE for _dev0's own port is the only thing that ends a stuck one,
    // and the root port REMOVE below matches it only when _dev0 is on the root port. Behind a
    // hub (an enumeration whose transfers died with the hub, or a TU_ASSERT that gave up) it
    // would stay "enumerating" for ever: every later attach deferred, and two deferred attaches
    // re-queue each other inside one tuh_task() call. So end _dev0's port first. Address 0 is
    // never a configured device, so this returns _dev0's port; when it is a hub port whose
    // enumeration had in fact completed, removing that port is part of the reset anyway.
    hcd_devtree_info_t dev0 = {0};
    hcd_devtree_get_info(0, &dev0);
    if (dev0.hub_addr != 0) {
        hcd_event_t event = {.rhport = dev0.rhport, .event_id = HCD_EVENT_DEVICE_REMOVE};
        event.connection.hub_addr = dev0.hub_addr;
        event.connection.hub_port = dev0.hub_port;
        hcd_event_handler(&event, false);
    }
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

bool j2t_usb_in_endpoint_busy(uint8_t daddr) {
    // A hub has one endpoint besides EP0, its status change interrupt IN endpoint; TinyUSB keeps
    // a transfer pending on it (NAKed until something changes) whenever it is polling the hub.
    for (uint8_t ep = 1; ep < CFG_TUH_ENDPOINT_MAX; ++ep) {
        if (usbh_edpt_busy(daddr, (uint8_t)(TUSB_DIR_IN_MASK | ep))) {
            return true;
        }
    }
    return false;
}

uint32_t j2t_usb_frame_number(void) {
    return hcd_frame_number(BOARD_TUH_RHPORT);
}

// --- Result of the HID transfer being completed (see CMakeLists.txt, --wrap=hidh_xfer_cb) ---

// Core 1 task context only (TinyUSB calls hidh_xfer_cb from tuh_task()).
static xfer_result_t g_hid_xfer_result = XFER_RESULT_SUCCESS;

bool __real_hidh_xfer_cb(uint8_t daddr, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes);

bool __wrap_hidh_xfer_cb(uint8_t daddr, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
    g_hid_xfer_result = result;
    const bool handled = __real_hidh_xfer_cb(daddr, ep_addr, result, xferred_bytes);
    g_hid_xfer_result = XFER_RESULT_SUCCESS;
    return handled;
}

bool j2t_usb_hid_xfer_failed(void) {
    return g_hid_xfer_result != XFER_RESULT_SUCCESS;
}
