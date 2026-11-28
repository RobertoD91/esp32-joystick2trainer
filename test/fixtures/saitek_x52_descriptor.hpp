// SPDX-License-Identifier: MIT
// HID report descriptor of the Saitek X52 Flight Control System (VID 0x06A3, PID 0x075C), 119
// bytes. Not captured from a device on this project's bench: the same bytes were published twice,
// independently,
//   - as the kernel rdesc dump in Ubuntu Launchpad bug 492056 (comments 14 and 20, 2010; the
//     same report lists the device as 06a3:075c with wDescriptorLength 0x0077 = 119), and
//   - as a usbhid-dump in nirenjan/libx52 issue #21 (2020), decoded in that project as
//     docs/specs/x52_hid_report.txt.
// Input report: 14 bytes, no report ID. X, Y 11 bit; Rz (twist) 10 bit; Z (throttle lever), Rx,
// Ry (throttle rotaries), Slider 8 bit; 34 buttons; one 8-way hat with a null state; the throttle
// mouse mini-stick on the Game Controls page (two 4-bit fields).
#pragma once

#include <cstddef>
#include <cstdint>

namespace fixtures {

constexpr uint8_t kSaitekX52Descriptor[] = {
    0x05, 0x01,              // Usage Page (Generic Desktop)
    0x09, 0x04,              // Usage (Joystick)
    0xA1, 0x01,              // Collection (Application)
    0x09, 0x01,              //   Usage (Pointer)
    0xA1, 0x00,              //   Collection (Physical)
    0x09, 0x30,              //     Usage (X)
    0x09, 0x31,              //     Usage (Y)
    0x15, 0x00,              //     Logical Minimum (0)
    0x26, 0xFF, 0x07,        //     Logical Maximum (2047)
    0x75, 0x0B,              //     Report Size (11)
    0x95, 0x02,              //     Report Count (2)
    0x81, 0x02,              //     Input (Data,Var,Abs)               bits 0..21
    0x09, 0x35,              //     Usage (Rz)
    0x15, 0x00,              //     Logical Minimum (0)
    0x26, 0xFF, 0x03,        //     Logical Maximum (1023)
    0x75, 0x0A,              //     Report Size (10)
    0x95, 0x01,              //     Report Count (1)
    0x81, 0x02,              //     Input (Data,Var,Abs)               bits 22..31
    0x09, 0x32,              //     Usage (Z)
    0x09, 0x33,              //     Usage (Rx)
    0x09, 0x34,              //     Usage (Ry)
    0x09, 0x36,              //     Usage (Slider)
    0x15, 0x00,              //     Logical Minimum (0)
    0x26, 0xFF, 0x00,        //     Logical Maximum (255)
    0x75, 0x08,              //     Report Size (8)
    0x95, 0x04,              //     Report Count (4)
    0x81, 0x02,              //     Input (Data,Var,Abs)               bytes 4..7
    0x05, 0x09,              //     Usage Page (Button)
    0x19, 0x01,              //     Usage Minimum (1)
    0x29, 0x22,              //     Usage Maximum (34)
    0x15, 0x00,              //     Logical Minimum (0)
    0x25, 0x01,              //     Logical Maximum (1)
    0x95, 0x22,              //     Report Count (34)
    0x75, 0x01,              //     Report Size (1)
    0x81, 0x02,              //     Input (Data,Var,Abs)               bits 64..97
    0x75, 0x02,              //     Report Size (2)
    0x95, 0x01,              //     Report Count (1)
    0x81, 0x01,              //     Input (Const)                      bits 98..99
    0x05, 0x01,              //     Usage Page (Generic Desktop)
    0x09, 0x39,              //     Usage (Hat switch)
    0x15, 0x01,              //     Logical Minimum (1)
    0x25, 0x08,              //     Logical Maximum (8)
    0x35, 0x00,              //     Physical Minimum (0)
    0x46, 0x3B, 0x01,        //     Physical Maximum (315)
    0x66, 0x14, 0x00,        //     Unit (degrees)
    0x75, 0x04,              //     Report Size (4)
    0x95, 0x01,              //     Report Count (1)
    0x81, 0x42,              //     Input (Data,Var,Abs,Null State)    bits 100..103
    0x05, 0x05,              //     Usage Page (Game Controls)
    0x09, 0x24,              //     Usage (Move Right/Left)
    0x09, 0x26,              //     Usage (Move Up/Down)
    0x15, 0x00,              //     Logical Minimum (0)
    0x25, 0x0F,              //     Logical Maximum (15)
    0x75, 0x04,              //     Report Size (4)
    0x95, 0x02,              //     Report Count (2)
    0x81, 0x02,              //     Input (Data,Var,Abs)               bits 104..111
    0xC0,                    //   End Collection
    0xC0,                    // End Collection
};

constexpr std::size_t kSaitekX52DescriptorLen = sizeof(kSaitekX52Descriptor);

}  // namespace fixtures
