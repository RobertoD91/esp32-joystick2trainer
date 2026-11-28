// SPDX-License-Identifier: MIT
// Unit tests for the HID report descriptor parser and the joystick decoder.
#include <unity.h>

#include <cstring>

#include "fixtures/saitek_x52_descriptor.hpp"
#include "fixtures/sidewinder_ffb2_descriptor.hpp"
#include "hid/joystick_decoder.hpp"
#include "hid/report_descriptor.hpp"
#include "rc/mapping.hpp"
#include "rc/profiles.hpp"

using namespace hid;

void setUp() {}
void tearDown() {}

static const InputField* findField(const ParsedDescriptor& d, uint8_t report_id, uint16_t page, uint16_t usage) {
    for (std::size_t i = 0; i < d.field_count; ++i) {
        const InputField& f = d.fields[i];
        if (f.report_id == report_id && f.usage_page == page && f.usage == usage) {
            return &f;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------- SideWinder FFB2

static void test_ffb2_descriptor_parses() {
    ParsedDescriptor d;
    const ParseResult r = parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d);
    TEST_ASSERT_EQUAL(ParseResult::Ok, r);
    TEST_ASSERT_TRUE(d.uses_report_ids);
    TEST_ASSERT_EQUAL_UINT16(kPageGenericDesktop, d.application_usage_page);
    TEST_ASSERT_EQUAL_UINT16(kUsageJoystick, d.application_usage);
    TEST_ASSERT_EQUAL_UINT32(12, d.reportBytes(1));  // 96 bits of payload
    TEST_ASSERT_EQUAL_UINT32(2, d.reportBytes(2));   // PID state report

    const InputField* x = findField(d, 1, kPageGenericDesktop, kUsageX);
    TEST_ASSERT_NOT_NULL(x);
    TEST_ASSERT_EQUAL_UINT16(0, x->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(10, x->bit_size);
    TEST_ASSERT_EQUAL_INT32(-512, x->logical_min);
    TEST_ASSERT_EQUAL_INT32(511, x->logical_max);

    const InputField* y = findField(d, 1, kPageGenericDesktop, kUsageY);
    TEST_ASSERT_NOT_NULL(y);
    TEST_ASSERT_EQUAL_UINT16(16, y->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(10, y->bit_size);

    const InputField* rz = findField(d, 1, kPageGenericDesktop, kUsageRz);
    TEST_ASSERT_NOT_NULL(rz);
    TEST_ASSERT_EQUAL_UINT16(32, rz->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(6, rz->bit_size);
    TEST_ASSERT_EQUAL_INT32(-32, rz->logical_min);
    TEST_ASSERT_EQUAL_INT32(31, rz->logical_max);

    const InputField* slider = findField(d, 1, kPageGenericDesktop, kUsageSlider);
    TEST_ASSERT_NOT_NULL(slider);
    TEST_ASSERT_EQUAL_UINT16(40, slider->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(7, slider->bit_size);
    TEST_ASSERT_EQUAL_INT32(0, slider->logical_min);
    TEST_ASSERT_EQUAL_INT32(127, slider->logical_max);

    const InputField* hat = findField(d, 1, kPageGenericDesktop, kUsageHatSwitch);
    TEST_ASSERT_NOT_NULL(hat);
    TEST_ASSERT_EQUAL_UINT16(48, hat->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(4, hat->bit_size);
    TEST_ASSERT_EQUAL_INT32(7, hat->logical_max);

    for (uint16_t b = 1; b <= 8; ++b) {
        const InputField* btn = findField(d, 1, kPageButton, b);
        TEST_ASSERT_NOT_NULL(btn);
        TEST_ASSERT_EQUAL_UINT16(56 + (b - 1), btn->bit_offset);
        TEST_ASSERT_EQUAL_UINT8(1, btn->bit_size);
        TEST_ASSERT_FALSE(btn->is_array);
    }
    TEST_ASSERT_NULL(findField(d, 1, kPageButton, 9));
}

static void test_ffb2_decoder_bindings() {
    ParsedDescriptor d;
    TEST_ASSERT_EQUAL(ParseResult::Ok,
                      parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d));
    JoystickDecoder dec;
    TEST_ASSERT_TRUE(dec.configure(d));
    TEST_ASSERT_TRUE(dec.usesReportIds());
    TEST_ASSERT_EQUAL_UINT32(8, dec.buttonCount());
    TEST_ASSERT_TRUE(dec.axisBinding(rc::Axis::X).present);
    TEST_ASSERT_TRUE(dec.axisBinding(rc::Axis::Y).present);
    TEST_ASSERT_TRUE(dec.axisBinding(rc::Axis::Rz).present);
    TEST_ASSERT_TRUE(dec.axisBinding(rc::Axis::Slider).present);
    TEST_ASSERT_FALSE(dec.axisBinding(rc::Axis::Z).present);
    TEST_ASSERT_FALSE(dec.axisBinding(rc::Axis::Throttle).present);
    TEST_ASSERT_TRUE(dec.hatBinding().present);
}

static void test_ffb2_decode_extremes() {
    ParsedDescriptor d;
    parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d);
    JoystickDecoder dec;
    dec.configure(d);

    // Report ID 1: X = -512 (0x200), Y = +511 (0x1FF), Rz = -32 (0x20), slider = 127,
    // hat = 2 (right), buttons 1 and 3 pressed, 4 bytes of padding.
    const uint8_t report[13] = {0x01, 0x00, 0x02, 0xFF, 0x01, 0x20, 0x7F, 0x02, 0x05, 0, 0, 0, 0};
    rc::InputState s;
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, s.axis[static_cast<int>(rc::Axis::X)]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, s.axis[static_cast<int>(rc::Axis::Y)]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, s.axis[static_cast<int>(rc::Axis::Rz)]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, s.axis[static_cast<int>(rc::Axis::Slider)]);
    TEST_ASSERT_TRUE(s.axis_present[static_cast<int>(rc::Axis::X)]);
    TEST_ASSERT_FALSE(s.axis_present[static_cast<int>(rc::Axis::Z)]);
    TEST_ASSERT_EQUAL_INT8(2, s.hat);
    TEST_ASSERT_EQUAL_INT8(1, s.hatX());
    TEST_ASSERT_EQUAL_INT8(0, s.hatY());
    TEST_ASSERT_EQUAL_HEX32(0x05, s.buttons);
    TEST_ASSERT_TRUE(s.button(0));
    TEST_ASSERT_FALSE(s.button(1));
    TEST_ASSERT_TRUE(s.button(2));
    TEST_ASSERT_EQUAL_UINT8(8, s.button_count);
}

static void test_ffb2_decode_center_and_hat_null() {
    ParsedDescriptor d;
    parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d);
    JoystickDecoder dec;
    dec.configure(d);

    // X = 0, Y = 0, Rz = 0, slider = 64, hat = 8 (null state), no buttons.
    const uint8_t report[13] = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x08, 0x00, 0, 0, 0, 0};
    rc::InputState s;
    s.buttons = 0xFF;  // must be cleared by the new report
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, s.axis[static_cast<int>(rc::Axis::X)]);
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, s.axis[static_cast<int>(rc::Axis::Y)]);
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, s.axis[static_cast<int>(rc::Axis::Rz)]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, s.axis[static_cast<int>(rc::Axis::Slider)]);
    TEST_ASSERT_EQUAL_INT8(-1, s.hat);
    TEST_ASSERT_EQUAL_HEX32(0x00, s.buttons);
}

static void test_ffb2_other_report_id_is_ignored() {
    ParsedDescriptor d;
    parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d);
    JoystickDecoder dec;
    dec.configure(d);

    rc::InputState s;
    s.buttons = 0x81;
    s.axis[static_cast<int>(rc::Axis::X)] = 0.5f;
    const uint8_t pid_state[3] = {0x02, 0xFF, 0xFF};
    TEST_ASSERT_FALSE(dec.decode(pid_state, sizeof(pid_state), s));
    TEST_ASSERT_EQUAL_HEX32(0x81, s.buttons);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, s.axis[static_cast<int>(rc::Axis::X)]);
}

static void test_ffb2_truncated_report_is_safe() {
    ParsedDescriptor d;
    parse(fixtures::kSideWinderFfb2Descriptor, fixtures::kSideWinderFfb2DescriptorLen, d);
    JoystickDecoder dec;
    dec.configure(d);

    // Only X and Y fit; the rest must be skipped without reading out of bounds.
    const uint8_t report[5] = {0x01, 0xFF, 0x01, 0x00, 0x02};
    rc::InputState s;
    s.buttons = 0x01;
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, s.axis[static_cast<int>(rc::Axis::X)]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, s.axis[static_cast<int>(rc::Axis::Y)]);
    TEST_ASSERT_EQUAL_HEX32(0x01, s.buttons);  // untouched
}

// ---------------------------------------------------------------- generic gamepad, no report IDs

static const uint8_t kGamepadDescriptor[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x05,        // Usage (Gamepad)
    0xA1, 0x01,        // Collection (Application)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x0C,        //   Report Count (12)
    0x05, 0x09,        //   Usage Page (Button)
    0x19, 0x01,        //   Usage Minimum (1)
    0x29, 0x0C,        //   Usage Maximum (12)
    0x81, 0x02,        //   Input (Data,Var,Abs)          -> bits 0..11
    0x95, 0x04,        //   Report Count (4)
    0x81, 0x01,        //   Input (Const)                 -> bits 12..15
    0x05, 0x01,        //   Usage Page (Generic Desktop)
    0x25, 0x07,        //   Logical Maximum (7)
    0x46, 0x3B, 0x01,  //   Physical Maximum (315)
    0x75, 0x04,        //   Report Size (4)
    0x95, 0x01,        //   Report Count (1)
    0x65, 0x14,        //   Unit (degrees)
    0x09, 0x39,        //   Usage (Hat switch)
    0x81, 0x42,        //   Input (Data,Var,Abs,Null)     -> bits 16..19
    0x65, 0x00,        //   Unit (none)
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x04,        //   Report Size (4)
    0x81, 0x01,        //   Input (Const)                 -> bits 20..23
    0x26, 0xFF, 0x00,  //   Logical Maximum (255)
    0x46, 0xFF, 0x00,  //   Physical Maximum (255)
    0x09, 0x30,        //   Usage (X)
    0x09, 0x31,        //   Usage (Y)
    0x09, 0x32,        //   Usage (Z)
    0x09, 0x35,        //   Usage (Rz)
    0x75, 0x08,        //   Report Size (8)
    0x95, 0x04,        //   Report Count (4)
    0x81, 0x02,        //   Input (Data,Var,Abs)          -> bytes 3..6
    0xC0,              // End Collection
};

static void test_gamepad_without_report_ids() {
    ParsedDescriptor d;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parse(kGamepadDescriptor, sizeof(kGamepadDescriptor), d));
    TEST_ASSERT_FALSE(d.uses_report_ids);
    TEST_ASSERT_EQUAL_UINT16(kUsageGamepad, d.application_usage);
    TEST_ASSERT_EQUAL_UINT32(7, d.reportBytes(0));

    JoystickDecoder dec;
    TEST_ASSERT_TRUE(dec.configure(d));
    TEST_ASSERT_EQUAL_UINT32(12, dec.buttonCount());
    TEST_ASSERT_EQUAL_UINT16(24, dec.axisBinding(rc::Axis::X).field.bit_offset);
    TEST_ASSERT_EQUAL_UINT16(48, dec.axisBinding(rc::Axis::Rz).field.bit_offset);

    // buttons 1, 3 and 12; hat = 6 (left); X=0, Y=255, Z=128, Rz=64
    const uint8_t report[7] = {0x05, 0x08, 0x06, 0x00, 0xFF, 0x80, 0x40};
    rc::InputState s;
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_EQUAL_HEX32((1u << 0) | (1u << 2) | (1u << 11), s.buttons);
    TEST_ASSERT_EQUAL_INT8(6, s.hat);
    TEST_ASSERT_EQUAL_INT8(-1, s.hatX());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, s.axis[static_cast<int>(rc::Axis::X)]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, s.axis[static_cast<int>(rc::Axis::Y)]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, s.axis[static_cast<int>(rc::Axis::Z)]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -0.5f, s.axis[static_cast<int>(rc::Axis::Rz)]);
}

// ---------------------------------------------------------------- array-style buttons

static const uint8_t kArrayButtonDescriptor[] = {
    0x05, 0x01,  // Usage Page (Generic Desktop)
    0x09, 0x04,  // Usage (Joystick)
    0xA1, 0x01,  // Collection (Application)
    0x05, 0x09,  //   Usage Page (Button)
    0x19, 0x01,  //   Usage Minimum (1)
    0x29, 0x10,  //   Usage Maximum (16)
    0x15, 0x01,  //   Logical Minimum (1)
    0x25, 0x10,  //   Logical Maximum (16)
    0x75, 0x08,  //   Report Size (8)
    0x95, 0x02,  //   Report Count (2)
    0x81, 0x00,  //   Input (Data,Array,Abs)  -> two bytes, each the number of a pressed button
    0x05, 0x01,  //   Usage Page (Generic Desktop)
    0x09, 0x30,  //   Usage (X)
    0x15, 0x81,  //   Logical Minimum (-127)
    0x25, 0x7F,  //   Logical Maximum (127)
    0x75, 0x08,  //   Report Size (8)
    0x95, 0x01,  //   Report Count (1)
    0x81, 0x02,  //   Input (Data,Var,Abs)
    0xC0,        // End Collection
};

static void test_array_buttons_and_signed_axis() {
    ParsedDescriptor d;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parse(kArrayButtonDescriptor, sizeof(kArrayButtonDescriptor), d));
    TEST_ASSERT_EQUAL_UINT32(2, d.field_count);
    TEST_ASSERT_TRUE(d.fields[0].is_array);
    TEST_ASSERT_EQUAL_UINT8(2, d.fields[0].count);
    TEST_ASSERT_EQUAL_UINT16(1, d.fields[0].usage);
    TEST_ASSERT_EQUAL_UINT16(16, d.fields[0].usage_max);

    JoystickDecoder dec;
    TEST_ASSERT_TRUE(dec.configure(d));
    TEST_ASSERT_EQUAL_UINT32(16, dec.buttonCount());

    rc::InputState s;
    const uint8_t report1[3] = {3, 7, 0x7F};
    TEST_ASSERT_TRUE(dec.decode(report1, sizeof(report1), s));
    TEST_ASSERT_EQUAL_HEX32((1u << 2) | (1u << 6), s.buttons);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, s.axis[static_cast<int>(rc::Axis::X)]);

    const uint8_t report2[3] = {0, 0, 0x81};  // released, X = -127
    TEST_ASSERT_TRUE(dec.decode(report2, sizeof(report2), s));
    TEST_ASSERT_EQUAL_HEX32(0, s.buttons);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, s.axis[static_cast<int>(rc::Axis::X)]);
}

// ---------------------------------------------------------------- robustness

static void test_parser_error_paths() {
    ParsedDescriptor d;
    TEST_ASSERT_EQUAL(ParseResult::NoInputFields, parse(nullptr, 0, d));
    const uint8_t empty[1] = {0xC0};
    TEST_ASSERT_EQUAL(ParseResult::NoInputFields, parse(empty, sizeof(empty), d));
    // Item announcing 2 data bytes but the descriptor ends early.
    const uint8_t truncated[2] = {0x05, 0x01};
    TEST_ASSERT_EQUAL(ParseResult::Truncated, parse(truncated, 1, d));
    // Cutting the FFB2 descriptor in the middle of an item must not crash.
    TEST_ASSERT_EQUAL(ParseResult::Truncated, parse(fixtures::kSideWinderFfb2Descriptor, 33, d));
    const uint8_t pop_without_push[] = {0x05, 0x01, 0xB4, 0x00};
    TEST_ASSERT_EQUAL(ParseResult::StackOverflow, parse(pop_without_push, sizeof(pop_without_push), d));
}

static void test_decoder_rejects_empty_input() {
    ParsedDescriptor d;
    parse(kGamepadDescriptor, sizeof(kGamepadDescriptor), d);
    JoystickDecoder dec;
    dec.configure(d);
    rc::InputState s;
    TEST_ASSERT_FALSE(dec.decode(nullptr, 0, s));
    const uint8_t one = 0;
    TEST_ASSERT_FALSE(dec.decode(&one, 0, s));
}

static void test_field_extraction_sign_extension() {
    InputField f;
    f.bit_offset = 4;
    f.bit_size = 6;
    f.logical_min = -32;
    f.logical_max = 31;
    // bits 4..9 of the payload = 0b100000 (-32)
    const uint8_t payload[2] = {0x00, 0x02};
    bool ok = false;
    TEST_ASSERT_EQUAL_INT32(-32, JoystickDecoder::extract(payload, sizeof(payload), f, 0, ok));
    TEST_ASSERT_TRUE(ok);
    f.logical_min = 0;
    TEST_ASSERT_EQUAL_INT32(32, JoystickDecoder::extract(payload, sizeof(payload), f, 0, ok));
    // Out of bounds element
    JoystickDecoder::extract(payload, sizeof(payload), f, 2, ok);
    TEST_ASSERT_FALSE(ok);
}

// ---------------------------------------------------------------- Saitek X52 (06A3:075C)

namespace {

/// Raw values of one X52 input report (14 bytes, no report ID).
struct X52Raw {
    uint32_t x = 1024, y = 1024, rz = 512;  // 11, 11, 10 bit
    uint32_t z = 128, rx = 128, ry = 128, slider = 128;
    uint64_t buttons = 0;  // bit 0 = button 1, 34 buttons
    uint32_t hat = 0;      // 0 = centred (null), 1 = N ... 8 = NW
    uint32_t mouse_x = 8, mouse_y = 8;
};

void putBits(uint8_t* buf, uint32_t offset, uint32_t size, uint64_t value) {
    for (uint32_t b = 0; b < size; ++b) {
        if ((value >> b) & 1u) {
            buf[(offset + b) >> 3] |= static_cast<uint8_t>(1u << ((offset + b) & 7));
        }
    }
}

void packX52(const X52Raw& r, uint8_t (&out)[14]) {
    std::memset(out, 0, sizeof(out));
    putBits(out, 0, 11, r.x);
    putBits(out, 11, 11, r.y);
    putBits(out, 22, 10, r.rz);
    putBits(out, 32, 8, r.z);
    putBits(out, 40, 8, r.rx);
    putBits(out, 48, 8, r.ry);
    putBits(out, 56, 8, r.slider);
    putBits(out, 64, 34, r.buttons);
    putBits(out, 100, 4, r.hat);
    putBits(out, 104, 4, r.mouse_x);
    putBits(out, 108, 4, r.mouse_y);
}

float axisOf(const rc::InputState& s, rc::Axis a) {
    return s.axis[static_cast<std::size_t>(a)];
}

}  // namespace

static void test_x52_descriptor_parses() {
    ParsedDescriptor d;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parse(fixtures::kSaitekX52Descriptor, fixtures::kSaitekX52DescriptorLen, d));
    TEST_ASSERT_EQUAL_UINT32(119, fixtures::kSaitekX52DescriptorLen);
    TEST_ASSERT_FALSE(d.uses_report_ids);
    TEST_ASSERT_EQUAL_UINT16(kPageGenericDesktop, d.application_usage_page);
    TEST_ASSERT_EQUAL_UINT16(kUsageJoystick, d.application_usage);
    TEST_ASSERT_EQUAL_UINT32(14, d.reportBytes(0));

    struct Expected {
        uint16_t usage;
        uint16_t offset;
        uint8_t size;
        int32_t max;
    };
    // Descriptor order: X, Y, Rz, then Z, Rx, Ry, Slider.
    const Expected axes[] = {{kUsageX, 0, 11, 2047},    {kUsageY, 11, 11, 2047}, {kUsageRz, 22, 10, 1023},
                             {kUsageZ, 32, 8, 255},     {kUsageRx, 40, 8, 255},  {kUsageRy, 48, 8, 255},
                             {kUsageSlider, 56, 8, 255}};
    for (const Expected& e : axes) {
        const InputField* f = findField(d, 0, kPageGenericDesktop, e.usage);
        TEST_ASSERT_NOT_NULL(f);
        TEST_ASSERT_EQUAL_UINT16(e.offset, f->bit_offset);
        TEST_ASSERT_EQUAL_UINT8(e.size, f->bit_size);
        TEST_ASSERT_EQUAL_INT32(0, f->logical_min);
        TEST_ASSERT_EQUAL_INT32(e.max, f->logical_max);
        TEST_ASSERT_FALSE(f->is_array);
    }
    for (uint16_t b = 1; b <= 34; ++b) {
        const InputField* btn = findField(d, 0, kPageButton, b);
        TEST_ASSERT_NOT_NULL(btn);
        TEST_ASSERT_EQUAL_UINT16(64 + (b - 1), btn->bit_offset);
    }
    const InputField* hat = findField(d, 0, kPageGenericDesktop, kUsageHatSwitch);
    TEST_ASSERT_NOT_NULL(hat);
    TEST_ASSERT_EQUAL_UINT16(100, hat->bit_offset);
    TEST_ASSERT_EQUAL_UINT8(4, hat->bit_size);
    TEST_ASSERT_EQUAL_INT32(1, hat->logical_min);
    TEST_ASSERT_EQUAL_INT32(8, hat->logical_max);
    // The throttle's mouse mini-stick is on the Game Controls page (not bound by the decoder).
    const InputField* mx = findField(d, 0, 0x05, 0x24);
    TEST_ASSERT_NOT_NULL(mx);
    TEST_ASSERT_EQUAL_UINT16(104, mx->bit_offset);
}

static void test_x52_decoder_bindings() {
    ParsedDescriptor d;
    parse(fixtures::kSaitekX52Descriptor, fixtures::kSaitekX52DescriptorLen, d);
    JoystickDecoder dec;
    TEST_ASSERT_TRUE(dec.configure(d));
    TEST_ASSERT_FALSE(dec.usesReportIds());
    const rc::Axis present[] = {rc::Axis::X,  rc::Axis::Y,  rc::Axis::Z,     rc::Axis::Rx,
                                rc::Axis::Ry, rc::Axis::Rz, rc::Axis::Slider};
    for (rc::Axis a : present) {
        TEST_ASSERT_TRUE_MESSAGE(dec.axisBinding(a).present, rc::axisName(a));
    }
    // No duplicate usages: nothing is aliased, no Simulation page axes.
    TEST_ASSERT_FALSE(dec.axisBinding(rc::Axis::Dial).present);
    TEST_ASSERT_FALSE(dec.axisBinding(rc::Axis::Throttle).present);
    TEST_ASSERT_FALSE(dec.axisBinding(rc::Axis::Rudder).present);
    TEST_ASSERT_EQUAL_UINT16(32, dec.axisBinding(rc::Axis::Z).field.bit_offset);
    TEST_ASSERT_EQUAL_UINT16(22, dec.axisBinding(rc::Axis::Rz).field.bit_offset);
    TEST_ASSERT_TRUE(dec.hatBinding().present);
    // 34 buttons in the descriptor, the decoder keeps the first 32 (33/34 are the mouse wheel).
    TEST_ASSERT_EQUAL_UINT32(32, dec.buttonCount());
}

static void test_x52_decode_report() {
    ParsedDescriptor d;
    parse(fixtures::kSaitekX52Descriptor, fixtures::kSaitekX52DescriptorLen, d);
    JoystickDecoder dec;
    dec.configure(d);

    X52Raw raw;
    raw.x = 0;      // full left
    raw.y = 2047;   // full back
    raw.rz = 1023;  // twist fully one way
    raw.z = 0;      // throttle at one end
    raw.rx = 255;
    raw.ry = 0;
    raw.slider = 255;
    raw.buttons = (1ull << 0) | (1ull << 14) | (1ull << 23) | (1ull << 33);  // 1, 15, 24, 34
    raw.hat = 3;                                                             // E
    uint8_t report[14];
    packX52(raw, report);

    rc::InputState s;
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, axisOf(s, rc::Axis::X));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, axisOf(s, rc::Axis::Y));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, axisOf(s, rc::Axis::Rz));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, axisOf(s, rc::Axis::Z));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, axisOf(s, rc::Axis::Rx));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -1.0f, axisOf(s, rc::Axis::Ry));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, axisOf(s, rc::Axis::Slider));
    TEST_ASSERT_EQUAL_HEX32((1u << 0) | (1u << 14) | (1u << 23), s.buttons);  // button 34 dropped
    TEST_ASSERT_EQUAL_UINT8(32, s.button_count);
    TEST_ASSERT_EQUAL_INT8(2, s.hat);  // 1..8 -> 0..7, E = 2
    TEST_ASSERT_EQUAL_INT8(1, s.hatX());
    TEST_ASSERT_EQUAL_INT8(0, s.hatY());

    // Centre and the hat's null state.
    raw = X52Raw{};
    raw.x = 1024;
    raw.y = 1023;
    raw.rz = 512;
    raw.z = 255;
    raw.hat = 0;
    packX52(raw, report);
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, axisOf(s, rc::Axis::X));
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, axisOf(s, rc::Axis::Y));
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.0f, axisOf(s, rc::Axis::Rz));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, axisOf(s, rc::Axis::Z));
    TEST_ASSERT_EQUAL_INT8(-1, s.hat);
    TEST_ASSERT_EQUAL_HEX32(0, s.buttons);
}

static void test_x52_profile_end_to_end() {
    // Real descriptor -> decoder -> built-in X52 profile -> RC channels (microseconds).
    ParsedDescriptor d;
    parse(fixtures::kSaitekX52Descriptor, fixtures::kSaitekX52DescriptorLen, d);
    JoystickDecoder dec;
    TEST_ASSERT_TRUE(dec.configure(d));
    const rc::DeviceProfile* profile = rc::findProfile(0x06A3, 0x075C);
    TEST_ASSERT_NOT_NULL(profile);
    const rc::MappingConfig mapping = profile->mapping();
    // Every axis the profile uses is one the decoder binds on this device.
    for (const rc::ChannelConfig& c : mapping.ch) {
        if (c.source == rc::SourceType::Axis) {
            TEST_ASSERT_TRUE(dec.axisBinding(static_cast<rc::Axis>(c.index)).present);
        }
    }
    rc::Mapper mapper;
    rc::InputState s;
    uint8_t report[14];

    // Stick right, stick pushed forward (Y = 0), throttle fully forward (Z = 0), twist right,
    // trigger pressed, hat up (1 = N).
    X52Raw raw;
    raw.x = 2047;
    raw.y = 0;
    raw.z = 0;
    raw.rz = 1023;
    raw.buttons = 1u;
    raw.hat = 1;
    packX52(raw, report);
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    rc::Frame f = mapper.map(s, mapping);
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[0]);  // aileron right
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[1]);  // elevator: stick forward = high
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[2]);  // throttle forward = full
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[3]);  // rudder right
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[4]);  // trigger
    TEST_ASSERT_EQUAL_UINT16(1000, f.us[5]);  // FIRE released
    TEST_ASSERT_EQUAL_UINT16(1500, f.us[6]);  // hat X centre
    TEST_ASSERT_EQUAL_UINT16(2000, f.us[7]);  // hat Y up

    // Opposite extremes, throttle at idle (lever back, Z = 255).
    raw = X52Raw{};
    raw.x = 0;
    raw.y = 2047;
    raw.z = 255;
    raw.rz = 0;
    packX52(raw, report);
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    f = mapper.map(s, mapping);
    TEST_ASSERT_EQUAL_UINT16(1000, f.us[0]);
    TEST_ASSERT_EQUAL_UINT16(1000, f.us[1]);
    TEST_ASSERT_EQUAL_UINT16(1000, f.us[2]);
    TEST_ASSERT_EQUAL_UINT16(1000, f.us[3]);

    // Centred stick with sensor noise inside the dead bands; throttle half way is exact (no
    // dead band on the lever).
    raw = X52Raw{};
    raw.x = 1024 + 15;  // ~1.5 % of half travel
    raw.y = 1023 - 15;
    raw.rz = 512 + 20;  // ~3.9 %: inside the twist's 5 % dead band
    raw.z = 64;         // a quarter of the travel from the front: 75 % throttle
    packX52(raw, report);
    TEST_ASSERT_TRUE(dec.decode(report, sizeof(report), s));
    f = mapper.map(s, mapping);
    TEST_ASSERT_EQUAL_UINT16(1500, f.us[0]);
    TEST_ASSERT_EQUAL_UINT16(1500, f.us[1]);
    TEST_ASSERT_EQUAL_UINT16(1500, f.us[3]);
    TEST_ASSERT_UINT16_WITHIN(3, 1749, f.us[2]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_ffb2_descriptor_parses);
    RUN_TEST(test_ffb2_decoder_bindings);
    RUN_TEST(test_ffb2_decode_extremes);
    RUN_TEST(test_ffb2_decode_center_and_hat_null);
    RUN_TEST(test_ffb2_other_report_id_is_ignored);
    RUN_TEST(test_ffb2_truncated_report_is_safe);
    RUN_TEST(test_gamepad_without_report_ids);
    RUN_TEST(test_array_buttons_and_signed_axis);
    RUN_TEST(test_parser_error_paths);
    RUN_TEST(test_decoder_rejects_empty_input);
    RUN_TEST(test_field_extraction_sign_extension);
    RUN_TEST(test_x52_descriptor_parses);
    RUN_TEST(test_x52_decoder_bindings);
    RUN_TEST(test_x52_decode_report);
    RUN_TEST(test_x52_profile_end_to_end);
    return UNITY_END();
}
