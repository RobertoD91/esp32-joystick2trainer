// SPDX-License-Identifier: MIT
// Force feedback for USB HID PID joysticks (RP2350): keeps a centring spring running on the
// device (the SideWinder Force Feedback 2 is loose until the host creates one) and offers a
// short vibration test. Same behaviour as the ESP32 version (src/app/ffb.hpp); all USB traffic
// happens on core 1 in poll(), commands from the console arrive through a cross-core queue.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "hid/pid.hpp"
#include "hid/report_descriptor.hpp"
#include "pico/critical_section.h"
#include "pico/util/queue.h"

namespace app {

class ConfigStore;

class FfbController {
public:
    struct Status {
        bool device_connected = false;
        bool pid_device = false;
        char reason[48] = {0};
        bool out_endpoint = false;
        bool initialised = false;
        int spring_block = -1;
        bool spring_running = false;
        uint8_t spring_pct = 0;
        bool state_valid = false;
        hid::pid::State state{};
        uint32_t state_reports = 0;
        bool pool_valid = false;
        hid::pid::PoolInfo pool{};
        bool direction_form = false;  ///< spring sent in the Linux-driver form (ffb.direction)
        char last_error[48] = {0};
    };

    explicit FfbController(ConfigStore& config);

    /// Core 1, USB layer: the joystick finished enumerating. The descriptor is copied.
    void onDeviceReady(uint8_t daddr, uint8_t idx, uint8_t itf_num, bool has_out_endpoint,
                       const hid::ParsedDescriptor& desc);
    /// Core 1, USB layer (TinyUSB callback): the joystick went away.
    void onDeviceGone();
    /// Core 1, USB layer (TinyUSB callback): a raw input report that is not joystick data
    /// (e.g. the PID state report).
    void onInputReport(const uint8_t* data, std::size_t len);

    /// Core 1 main loop: carry out pending work (blocking USB transfers).
    void poll();

    /// Any core: re-read ffb.* from the configuration and update the device (console `set`).
    void applyConfig();
    /// Any core: play a sine vibration for `ms` milliseconds (console test). Returns false
    /// when queued commands are backed up or no device is connected.
    bool requestRumble(uint32_t ms);

    /// Any core.
    Status status() const;

private:
    enum class Cmd : uint8_t { Apply, Rumble };
    struct Message {
        Cmd cmd;
        uint32_t arg;
    };

    class HidTransport : public hid::pid::Transport {
    public:
        void attach(uint8_t daddr, uint8_t idx, uint8_t itf_num, bool use_out_endpoint);
        void detach();
        /// Output reports currently go over the interrupt OUT endpoint (false: SET_REPORT).
        bool usesOutEndpoint() const { return out_endpoint_; }
        bool sendOutput(const hid::pid::Report& r) override;
        bool setFeature(const hid::pid::Report& r) override;
        bool getFeature(uint8_t report_id, std::size_t expected_len, hid::pid::Report& out) override;
        void delayMs(uint32_t ms) override;

    private:
        bool setReport(uint8_t type, const hid::pid::Report& r);
        bool alive() const;

        uint8_t daddr_ = 0;
        uint8_t idx_ = 0;
        uint8_t itf_num_ = 0;
        bool out_endpoint_ = false;
    };

    void handleConnect();
    void handleDisconnect();
    void handleApply();
    void handleRumble(uint32_t ms);
    void setError(const char* text);
    void publish();

    ConfigStore& config_;
    queue_t queue_;
    mutable critical_section_t cs_;

    // Core 1 only.
    bool connect_pending_ = false;
    bool disconnect_pending_ = false;
    uint8_t pending_daddr_ = 0;
    uint8_t pending_idx_ = 0;
    uint8_t pending_itf_ = 0;
    bool pending_out_ = false;
    hid::ParsedDescriptor descriptor_{};
    hid::ParsedDescriptor pending_descriptor_{};
    hid::pid::Device device_{};
    HidTransport transport_{};
    bool connected_ = false;
    Status st_{};
    bool pid_ready_ = false;

    Status published_{};  // guarded by cs_
    std::atomic<bool> rumble_allowed_{false};
};

}  // namespace app
