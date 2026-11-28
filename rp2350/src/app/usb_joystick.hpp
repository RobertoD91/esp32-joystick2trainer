// SPDX-License-Identifier: MIT
// USB host side (RP2350, TinyUSB): takes the first HID interface that decodes as a joystick,
// parses its report descriptor and feeds decoded reports into the InputHub. Handles hot plug
// and unplug. Runs on core 1; the accessors for the console are safe from core 0.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "hid/joystick_decoder.hpp"
#include "hid/report_descriptor.hpp"
#include "pico/critical_section.h"
#include "rc/input_state.hpp"

namespace app {

class InputHub;
class FfbController;
class ConfigStore;

struct DeviceInfo {
    bool valid = false;
    uint16_t vid = 0;
    uint16_t pid = 0;
    char product[33] = {0};
    char manufacturer[33] = {0};
    uint8_t interface = 0;
    std::size_t descriptor_len = 0;
    hid::ParseResult parse_result = hid::ParseResult::NoInputFields;
    /// Built-in profile of the device (rc/profiles.hpp), nullptr when it uses the generic one.
    const char* profile = nullptr;
};

class UsbJoystick {
public:
    UsbJoystick(InputHub& hub, ConfigStore& config);

    /// Optional force-feedback controller notified about device lifecycle and PID reports.
    void attachFfb(FfbController* ffb) { ffb_ = ffb; }

    /// Core 1: start the USB host stack on the PIO USB port.
    void start();
    /// Core 1 main loop: USB host events and the work deferred until a device has finished
    /// enumerating (its strings, force feedback start-up).
    void poll();

    /// Console (any core): consistent copies.
    DeviceInfo deviceInfo() const;
    /// Decoder and the input side of the descriptor (input fields, report IDs, application
    /// usage) of the active joystick; false when there is none.
    bool snapshot(DeviceInfo& info, hid::ParsedDescriptor& descriptor, hid::JoystickDecoder& decoder) const;
    uint32_t rejectedReports() const { return rejected_reports_; }

    // TinyUSB callbacks (core 1, inside tuh_task()).
    void onHidMount(uint8_t daddr, uint8_t idx, const uint8_t* desc, uint16_t desc_len);
    void onHidUnmount(uint8_t daddr, uint8_t idx);
    void onDeviceMounted(uint8_t daddr);
    void onDeviceUnmounted(uint8_t daddr);
    void onReport(uint8_t daddr, uint8_t idx, const uint8_t* report, uint16_t len);

private:
    void applyProfile(DeviceInfo& info);
    void publish(const DeviceInfo& info, int slot);
    /// Forget the active joystick (outputs to failsafe, force feedback stopped).
    void dropActive();
    /// Recovery when the port cannot see plugs and unplugs (R13, see usb_joystick.cpp).
    void watchPort();
    void resetPort(const char* why);
    /// Forget the timers and the once-only limits of the hub and enumeration checks.
    void clearRecoveryState();

    InputHub& hub_;
    ConfigStore& config_;
    FfbController* ffb_ = nullptr;

    // The joystick we listen to (core 1 only). daddr 0 = none.
    uint8_t daddr_ = 0;
    uint8_t idx_ = 0;
    uint8_t itf_num_ = 0;
    bool has_out_endpoint_ = false;
    bool enumerated_ = false;  ///< tuh_mount_cb seen: the control pipe is ours to use
    bool strings_pending_ = false;
    bool ffb_pending_ = false;
    uint32_t generation_ = 0;        ///< incremented on every adopt/unplug
    uint32_t failed_transfers_ = 0;  ///< consecutive failed interrupt IN transfers
    int64_t last_failure_us_ = 0;
    bool reset_port_ = false;          ///< the joystick stopped answering: re-enumerate the port
    int64_t port_idle_since_us_ = -1;  ///< port occupied but no device configured since then
    int64_t next_port_check_us_ = 0;
    bool port_retry_logged_ = false;
    uint8_t dropped_daddr_ = 0;  ///< joystick dropped behind a hub, until the hub reports it
    int64_t dropped_at_us_ = 0;
    int64_t next_probe_us_ = 0;
    uint32_t probe_failures_ = 0;
    uint32_t mount_seen_ = 0;         ///< addresses whose tuh_mount_cb came (bit = address)
    int64_t stalled_since_us_ = -1;   ///< a configured device has not completed enumerating since
    bool stall_reset_spent_ = false;  ///< ...and the port was reset for it once already
    int64_t hub_idle_since_us_ = -1;  ///< the hub on the port has not been polled since
    int64_t hub_busy_since_us_ = -1;  ///< the hub on the port has been polled since
    bool hub_reset_spent_ = false;    ///< the port was reset once for a hub not polled
    rc::InputState state_{};

    // Descriptor and decoder, double buffered: core 1 parses a new device into the slot the
    // console is not allowed to read, then switches `active_slot_` under the lock.
    hid::ParsedDescriptor descriptors_[2]{};
    hid::JoystickDecoder decoders_[2]{};
    int active_slot_ = 0;

    mutable critical_section_t cs_;
    DeviceInfo info_{};  // guarded by cs_ (written on core 1, read by the console)
    std::atomic<uint32_t> rejected_reports_{0};
};

}  // namespace app
