// SPDX-License-Identifier: MIT
#include "app/usb_host.hpp"

#include <cstring>

#include "pico/time.h"
#include "pio_usb.h"
#include "platform.hpp"
#include "tusb.h"

namespace usbhost {

namespace {

// TinyUSB has one control pipe state for all devices: one control transfer at a time.
struct ControlState {
    volatile bool done = false;
    volatile uint8_t result = XFER_RESULT_INVALID;
    volatile uint16_t actual = 0;
    volatile uintptr_t tag = 0;
};
ControlState g_ctrl;
uintptr_t g_next_tag = 0;
// Data stage buffer. TinyUSB keeps using it until the transfer completes, which can be after
// a timeout, so it is static and only refilled once a new transfer has been accepted.
alignas(4) uint8_t g_ctrl_buffer[256];

struct OutState {
    volatile bool pending = false;
    volatile bool done = false;
    volatile uint16_t len = 0;
    uint8_t daddr = 0;
    uint8_t idx = 0;
};
OutState g_out;

void controlComplete(tuh_xfer_t* xfer) {
    if (xfer->user_data != g_ctrl.tag) {
        return;  // a transfer that already timed out
    }
    g_ctrl.result = static_cast<uint8_t>(xfer->result);
    g_ctrl.actual = static_cast<uint16_t>(xfer->actual_len);
    g_ctrl.done = true;
}

void utf16ToAscii(const uint8_t* desc, uint16_t desc_len, char* out, std::size_t out_len) {
    std::size_t n = 0;
    // String descriptor: bLength, bDescriptorType, then UTF-16LE code units.
    const uint16_t len = desc_len >= 2 && desc[0] <= desc_len ? desc[0] : 0;
    for (uint16_t i = 2; i + 1 < len && n + 1 < out_len; i += 2) {
        const uint16_t c = static_cast<uint16_t>(desc[i] | (desc[i + 1] << 8));
        out[n++] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
    }
    // Trailing blanks are common in product strings.
    while (n > 0 && out[n - 1] == ' ') {
        --n;
    }
    out[n] = '\0';
}

bool readString(uint8_t daddr, uint8_t index, char* out, std::size_t out_len) {
    out[0] = '\0';
    if (index == 0 || out_len == 0) {
        return false;
    }
    uint8_t buf[sizeof(g_ctrl_buffer)];
    uint16_t actual = 0;
    if (!controlTransfer(daddr, 0x80, TUSB_REQ_GET_DESCRIPTOR, static_cast<uint16_t>((TUSB_DESC_STRING << 8) | index),
                         0x0409, buf, sizeof(buf) - 1, &actual, 500)) {
        return false;
    }
    utf16ToAscii(buf, actual, out, out_len);
    return true;
}

}  // namespace

void start() {
    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    cfg.pin_dp = PICO_DEFAULT_PIO_USB_DP_PIN;  // D+ GPIO12, D- GPIO13 (the next pin)
    tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
    const tusb_rhport_init_t init = {TUSB_ROLE_HOST, TUSB_SPEED_AUTO};
    tusb_init(BOARD_TUH_RHPORT, &init);
}

void pumpFor(uint32_t ms) {
    const absolute_time_t until = make_timeout_time_ms(ms);
    while (!time_reached(until)) {
        tuh_task();
        platform::core1Heartbeat();
    }
}

bool controlTransfer(uint8_t daddr, uint8_t bm_request_type, uint8_t request, uint16_t value, uint16_t index,
                     uint8_t* data, uint16_t len, uint16_t* actual, uint32_t timeout_ms) {
    if (actual != nullptr) {
        *actual = 0;
    }
    if (len > sizeof(g_ctrl_buffer) || (len > 0 && data == nullptr)) {
        return false;
    }
    const bool device_to_host = (bm_request_type & 0x80) != 0;
    tusb_control_request_t setup = {};
    setup.bmRequestType = bm_request_type;
    setup.bRequest = request;
    setup.wValue = tu_htole16(value);
    setup.wIndex = tu_htole16(index);
    setup.wLength = tu_htole16(len);

    tuh_xfer_t xfer = {};
    xfer.daddr = daddr;
    xfer.ep_addr = 0;
    xfer.setup = &setup;
    xfer.buffer = len > 0 ? g_ctrl_buffer : nullptr;
    xfer.complete_cb = &controlComplete;
    xfer.user_data = ++g_next_tag;

    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    g_ctrl.done = false;
    g_ctrl.tag = xfer.user_data;
    // Rejected while the control pipe is busy (enumeration, hub, a timed-out transfer).
    while (!tuh_control_xfer(&xfer)) {
        if (time_reached(deadline) || !tuh_mounted(daddr)) {
            g_ctrl.tag = 0;
            return false;
        }
        tuh_task();
        platform::core1Heartbeat();
    }
    // Accepted: the data stage starts from tuh_task(), not before, so the buffer can still be
    // filled here.
    if (!device_to_host && len > 0) {
        std::memcpy(g_ctrl_buffer, data, len);
    }
    while (!g_ctrl.done) {
        if (time_reached(deadline)) {
            // The last stage may have completed in the SOF interrupt after the last tuh_task():
            // its event is queued, so look once more.
            tuh_task();
            if (g_ctrl.done) {
                break;
            }
            // TinyUSB has no control transfer timeout of its own: without the abort, a device
            // that NAKs forever would keep the (single, shared) control pipe busy.
            g_ctrl.tag = 0;
            tuh_edpt_abort_xfer(daddr, 0);
            // A completion queued between that tuh_task() and the abort would otherwise be taken
            // by the next control transfer as its own stage. After the abort endpoint 0 has no
            // transfer left in Pico-PIO-USB, so nothing new can be queued: drain it now, while
            // the control pipe is idle (TinyUSB ignores a success there; a failure reaches
            // controlComplete() with a tag that is no longer ours).
            tuh_task();
            return false;
        }
        tuh_task();
        platform::core1Heartbeat();
    }
    if (g_ctrl.result != XFER_RESULT_SUCCESS) {
        return false;
    }
    const uint16_t n = g_ctrl.actual <= len ? g_ctrl.actual : len;
    if (device_to_host && n > 0) {
        std::memcpy(data, g_ctrl_buffer, n);
    }
    if (actual != nullptr) {
        *actual = n;
    }
    return true;
}

void readStrings(uint8_t daddr, char* manufacturer, std::size_t manufacturer_len, char* product,
                 std::size_t product_len) {
    if (manufacturer_len > 0) {
        manufacturer[0] = '\0';
    }
    if (product_len > 0) {
        product[0] = '\0';
    }
    tusb_desc_device_t dev = {};
    uint16_t actual = 0;
    if (!controlTransfer(daddr, 0x80, TUSB_REQ_GET_DESCRIPTOR, TUSB_DESC_DEVICE << 8, 0,
                         reinterpret_cast<uint8_t*>(&dev), sizeof(dev), &actual, 500) ||
        actual < sizeof(dev)) {
        return;
    }
    readString(daddr, dev.iManufacturer, manufacturer, manufacturer_len);
    readString(daddr, dev.iProduct, product, product_len);
}

bool hidSendOut(uint8_t daddr, uint8_t idx, const uint8_t* data, uint16_t len, uint32_t timeout_ms) {
    if (len == 0 || len > CFG_TUH_HID_EPOUT_BUFSIZE) {
        return false;
    }
    const absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    g_out.pending = false;
    // Report ID 0: `data` already starts with the ID byte when the device uses IDs. Rejected
    // while the endpoint is still busy with the previous report.
    while (!tuh_hid_send_report(daddr, idx, 0, data, len)) {
        if (time_reached(deadline) || !tuh_hid_mounted(daddr, idx)) {
            return false;
        }
        tuh_task();
        platform::core1Heartbeat();
    }
    // Armed only now: a late completion of an earlier, timed-out report is not taken for ours.
    g_out.daddr = daddr;
    g_out.idx = idx;
    g_out.done = false;
    g_out.pending = true;
    while (!g_out.done) {
        if (time_reached(deadline)) {
            g_out.pending = false;
            return false;
        }
        tuh_task();
        platform::core1Heartbeat();
    }
    g_out.pending = false;
    return g_out.len == len;
}

void onHidReportSent(uint8_t daddr, uint8_t idx, uint16_t len) {
    if (g_out.pending && daddr == g_out.daddr && idx == g_out.idx) {
        g_out.len = len;
        g_out.done = true;
    }
}

}  // namespace usbhost

// TinyUSB's own waits (port reset 50 ms, attach debounce 450 ms, enumeration retries 100 ms)
// run inside tuh_task() on core 1. Replaces TinyUSB's weak default (a plain sleep) so that they
// count as progress for the supervisor: a device that keeps dropping off and reconnecting can
// hold core 1 in one tuh_task() call for as long as it does that, with no joystick active, and
// TinyUSB recovers by itself once it stops. Livelocks without delays still trip the supervisor.
extern "C" void tusb_time_delay_ms_api(uint32_t ms) {
    while (ms > 0) {
        const uint32_t slice = ms < 100 ? ms : 100;
        sleep_ms(slice);
        ms -= slice;
        if (get_core_num() == 1) {
            platform::core1Heartbeat();
        }
    }
}
