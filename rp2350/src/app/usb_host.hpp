// SPDX-License-Identifier: MIT
// TinyUSB host on the PIO USB port (USB-A) and blocking helpers with timeouts on top of its
// asynchronous API. Everything here runs on core 1.
//
// The blocking helpers run tuh_task() while they wait, so TinyUSB callbacks (reports, plug and
// unplug) keep being served. They must never be called from inside a TinyUSB callback, and a
// caller must expect the device to be gone when one returns false.
#pragma once

#include <cstddef>
#include <cstdint>

namespace usbhost {

/// Configure Pico-PIO-USB (D+ on GPIO12, D- on GPIO13) and start the TinyUSB host. Core 1;
/// the PIO USB start-of-frame interrupt runs on the calling core.
void start();

/// Run tuh_task() for `ms` milliseconds.
void pumpFor(uint32_t ms);

/// Control transfer on endpoint 0. `data` holds `len` bytes to send (host to device) or room
/// for `len` bytes (device to host). Waits for a busy control pipe first. `actual` (optional)
/// receives the number of data bytes transferred.
bool controlTransfer(uint8_t daddr, uint8_t bm_request_type, uint8_t request, uint16_t value, uint16_t index,
                     uint8_t* data, uint16_t len, uint16_t* actual, uint32_t timeout_ms);

/// Read the manufacturer and product strings (ASCII, other characters as '?'). Either can be
/// left empty when the device has none.
void readStrings(uint8_t daddr, char* manufacturer, std::size_t manufacturer_len, char* product,
                 std::size_t product_len);

/// Send raw bytes (report ID first when the device uses IDs) on the interrupt OUT endpoint of
/// HID interface `idx`. Returns false on error or timeout.
bool hidSendOut(uint8_t daddr, uint8_t idx, const uint8_t* data, uint16_t len, uint32_t timeout_ms);

/// Called by the TinyUSB "report sent" callback (usb_joystick.cpp owns the callbacks).
void onHidReportSent(uint8_t daddr, uint8_t idx, uint16_t len);

}  // namespace usbhost
