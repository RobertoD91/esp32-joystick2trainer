// SPDX-License-Identifier: MIT
// USB device descriptors of the console port (native USB, USB-C): one CDC ACM interface.
// VID:PID are the ones of the Pico SDK's own USB serial port, so the board shows up like any
// other Pico SDK program (no driver needed, same udev rules, 1200-baud BOOTSEL reset).
#include <string.h>

#include "pico/unique_id.h"
#include "tusb.h"

#define J2T_USB_VID 0x2E8A  // Raspberry Pi
#define J2T_USB_PID 0x0009  // Raspberry Pi Pico SDK CDC (RP2350)
#define J2T_USB_BCD 0x0100

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_TOTAL };

#define EPNUM_CDC_NOTIF 0x81
#define EPNUM_CDC_OUT 0x02
#define EPNUM_CDC_IN 0x82

enum { STRID_LANGID = 0, STRID_MANUFACTURER, STRID_PRODUCT, STRID_SERIAL, STRID_CDC };

static const tusb_desc_device_t kDeviceDescriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    // Interface Association Descriptor: CDC is a composite of two interfaces.
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = J2T_USB_VID,
    .idProduct = J2T_USB_PID,
    .bcdDevice = J2T_USB_BCD,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = STRID_SERIAL,
    .bNumConfigurations = 1,
};

const uint8_t* tud_descriptor_device_cb(void) {
    return (const uint8_t*)&kDeviceDescriptor;
}

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

static const uint8_t kConfigurationDescriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, STRID_CDC, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
};

const uint8_t* tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return kConfigurationDescriptor;
}

static const char* const kStrings[] = {
    [STRID_MANUFACTURER] = "joystick2trainer",
    [STRID_PRODUCT] = "joystick2trainer RP2350",
    [STRID_SERIAL] = NULL,  // the chip's unique ID
    [STRID_CDC] = "j2t console",
};

static uint16_t string_buffer[33];

const uint16_t* tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    size_t count = 0;
    if (index == STRID_LANGID) {
        string_buffer[1] = 0x0409;  // English (US)
        count = 1;
    } else {
        char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
        const char* str = NULL;
        if (index == STRID_SERIAL) {
            pico_get_unique_board_id_string(serial, sizeof(serial));
            str = serial;
        } else if (index < sizeof(kStrings) / sizeof(kStrings[0])) {
            str = kStrings[index];
        }
        if (str == NULL) {
            return NULL;
        }
        count = strlen(str);
        if (count > 32) {
            count = 32;
        }
        for (size_t i = 0; i < count; ++i) {
            string_buffer[1 + i] = (uint8_t)str[i];
        }
    }
    string_buffer[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * count + 2));
    return string_buffer;
}
