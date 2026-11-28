// SPDX-License-Identifier: MIT
#include "app/ffb.hpp"

#include <cstdio>
#include <cstring>

#include "app/config_store.hpp"
#include "app/usb_host.hpp"
#include "platform.hpp"
#include "tusb.h"

namespace app {

using platform::Lock;

namespace {
const char* TAG = "ffb";
constexpr uint32_t kTransferTimeoutMs = 500;
constexpr uint32_t kMaxRumbleMs = 5000;

// HID class requests (HID 1.11, 7.2).
constexpr uint8_t kReqGetReport = 0x01;
constexpr uint8_t kReqSetReport = 0x09;
constexpr uint8_t kReportTypeOutput = 2;
constexpr uint8_t kReportTypeFeature = 3;
constexpr uint8_t kClassInterfaceOut = 0x21;  // host to device, class, interface
constexpr uint8_t kClassInterfaceIn = 0xA1;   // device to host, class, interface
}  // namespace

// ------------------------------------------------------------------------------ transport

void FfbController::HidTransport::attach(uint8_t daddr, uint8_t idx, uint8_t itf_num, bool use_out_endpoint) {
    daddr_ = daddr;
    idx_ = idx;
    itf_num_ = itf_num;
    out_endpoint_ = use_out_endpoint;
}

void FfbController::HidTransport::detach() {
    daddr_ = 0;
    out_endpoint_ = false;
}

bool FfbController::HidTransport::alive() const {
    return daddr_ != 0 && tuh_hid_mounted(daddr_, idx_);
}

bool FfbController::HidTransport::setReport(uint8_t type, const hid::pid::Report& r) {
    // The data stage starts with the report ID byte when the device uses IDs, as in r.data.
    return usbhost::controlTransfer(daddr_, kClassInterfaceOut, kReqSetReport,
                                    static_cast<uint16_t>((type << 8) | r.id), itf_num_, const_cast<uint8_t*>(r.data),
                                    static_cast<uint16_t>(r.len), nullptr, kTransferTimeoutMs);
}

bool FfbController::HidTransport::sendOutput(const hid::pid::Report& r) {
    if (!alive() || r.len == 0) {
        return false;
    }
    if (out_endpoint_) {
        if (usbhost::hidSendOut(daddr_, idx_, r.data, static_cast<uint16_t>(r.len), kTransferTimeoutMs)) {
            return true;
        }
        if (!alive()) {
            return false;  // interface gone: no point in trying the control pipe
        }
        // Retried over the control pipe, which every HID device supports. If that works, stay
        // on it: a device that keeps failing on its OUT endpoint is not worth a timeout per
        // report.
        J2T_LOGW(TAG, "output report %u failed on the OUT endpoint, trying SET_REPORT", r.id);
    }
    if (!setReport(kReportTypeOutput, r)) {
        J2T_LOGW(TAG, "output report %u failed", r.id);
        return false;
    }
    if (out_endpoint_) {
        J2T_LOGW(TAG, "output reports now go over the control pipe");
        out_endpoint_ = false;
    }
    return true;
}

bool FfbController::HidTransport::setFeature(const hid::pid::Report& r) {
    if (!alive() || r.len == 0) {
        return false;
    }
    if (!setReport(kReportTypeFeature, r)) {
        J2T_LOGW(TAG, "set feature %u failed", r.id);
        return false;
    }
    return true;
}

bool FfbController::HidTransport::getFeature(uint8_t report_id, std::size_t expected_len, hid::pid::Report& out) {
    out = hid::pid::Report{};
    if (!alive() || expected_len == 0 || expected_len > hid::pid::kMaxReportBytes) {
        return false;
    }
    uint16_t len = 0;
    if (!usbhost::controlTransfer(daddr_, kClassInterfaceIn, kReqGetReport,
                                  static_cast<uint16_t>((kReportTypeFeature << 8) | report_id), itf_num_, out.data,
                                  static_cast<uint16_t>(expected_len), &len, kTransferTimeoutMs)) {
        J2T_LOGW(TAG, "get feature %u failed", report_id);
        return false;
    }
    out.id = report_id;
    out.len = len;
    return len > 0;
}

void FfbController::HidTransport::delayMs(uint32_t ms) {
    usbhost::pumpFor(ms ? ms : 1);
}

// ------------------------------------------------------------------------------ controller

FfbController::FfbController(ConfigStore& config) : config_(config) {
    platform::initLock(cs_);
    queue_init(&queue_, sizeof(Message), 8);
}

void FfbController::onDeviceReady(uint8_t daddr, uint8_t idx, uint8_t itf_num, bool has_out_endpoint,
                                  const hid::ParsedDescriptor& desc) {
    // Own copy: the USB layer parses the next device into its other buffer.
    pending_descriptor_ = desc;
    pending_daddr_ = daddr;
    pending_idx_ = idx;
    pending_itf_ = itf_num;
    pending_out_ = has_out_endpoint;
    connect_pending_ = true;
}

void FfbController::onDeviceGone() {
    // Called inside tuh_task(), possibly while poll() waits for a transfer: only flag it.
    pid_ready_ = false;
    rumble_allowed_ = false;
    connect_pending_ = false;
    disconnect_pending_ = true;
}

void FfbController::onInputReport(const uint8_t* data, std::size_t len) {
    if (!pid_ready_ || data == nullptr || len == 0) {
        return;
    }
    if (!device_.hasStateReport() || data[0] != device_.stateReportId()) {
        return;
    }
    hid::pid::State s;
    if (device_.decodeState(data, len, s)) {
        Lock lock(cs_);
        published_.state = s;
        published_.state_valid = true;
        ++published_.state_reports;
    }
}

void FfbController::applyConfig() {
    const Message m{Cmd::Apply, 0};
    queue_try_add(&queue_, &m);
}

bool FfbController::requestRumble(uint32_t ms) {
    if (!rumble_allowed_) {
        return false;
    }
    if (ms == 0) {
        ms = 600;
    }
    if (ms > kMaxRumbleMs) {
        ms = kMaxRumbleMs;
    }
    const Message m{Cmd::Rumble, ms};
    return queue_try_add(&queue_, &m);
}

FfbController::Status FfbController::status() const {
    Lock lock(cs_);
    return published_;
}

void FfbController::setError(const char* text) {
    std::snprintf(st_.last_error, sizeof(st_.last_error), "%s", text);
    J2T_LOGW(TAG, "%s", text);
}

void FfbController::publish() {
    if (st_.pid_device) {
        st_.out_endpoint = transport_.usesOutEndpoint();
    }
    Lock lock(cs_);
    const hid::pid::State state = published_.state;
    const bool state_valid = published_.state_valid;
    const uint32_t reports = published_.state_reports;
    published_ = st_;
    published_.state = state;
    published_.state_valid = state_valid;
    published_.state_reports = reports;
}

void FfbController::poll() {
    bool changed = false;
    if (disconnect_pending_) {
        disconnect_pending_ = false;
        handleDisconnect();
        changed = true;
    }
    if (connect_pending_) {
        connect_pending_ = false;
        handleConnect();
        changed = true;
    }
    Message m;
    while (!disconnect_pending_ && queue_try_remove(&queue_, &m)) {
        switch (m.cmd) {
            case Cmd::Apply:
                handleApply();
                break;
            case Cmd::Rumble:
                handleRumble(m.arg);
                break;
        }
        changed = true;
    }
    if (changed) {
        publish();
    }
}

void FfbController::handleConnect() {
    handleDisconnect();
    descriptor_ = pending_descriptor_;
    st_ = Status{};
    if (!tuh_hid_mounted(pending_daddr_, pending_idx_)) {
        return;  // already gone again
    }
    st_.device_connected = true;
    connected_ = true;

    if (!device_.configure(descriptor_, st_.reason, sizeof(st_.reason))) {
        st_.pid_device = false;
        J2T_LOGI(TAG, "no force feedback: %s", st_.reason);
        return;
    }
    st_.pid_device = true;
    st_.out_endpoint = pending_out_;
    transport_.attach(pending_daddr_, pending_idx_, pending_itf_, pending_out_);
    J2T_LOGI(TAG, "PID device: effect blocks %d..%d, output reports via %s", device_.blockIndexMin(),
             device_.blockIndexMax(), st_.out_endpoint ? "interrupt OUT endpoint" : "control SET_REPORT");
    pid_ready_ = true;
    rumble_allowed_ = true;

    hid::pid::Controller ctl(device_, transport_);
    st_.initialised = ctl.initialise();
    if (!st_.initialised) {
        setError("device initialisation failed");
    }
    // Diagnostics for the bench test: effect memory and who manages it. With a host-managed
    // pool the host would have to lay out the parameter blocks itself, which (like the Linux
    // driver) this code does not do; the SideWinder FFB2 is device managed.
    st_.pool_valid = ctl.readPool(st_.pool);
    if (st_.pool_valid) {
        J2T_LOGI(TAG, "PID pool: %lu bytes, %lu simultaneous effects, %s",
                 static_cast<unsigned long>(st_.pool.ram_pool_size),
                 static_cast<unsigned long>(st_.pool.simultaneous_max),
                 !st_.pool.has_device_managed_flag ? "pool management not reported"
                 : st_.pool.device_managed         ? "device managed"
                                                   : "HOST managed (unsupported, effects may not load)");
    }
    handleApply();
}

void FfbController::handleDisconnect() {
    pid_ready_ = false;
    rumble_allowed_ = false;
    connected_ = false;
    transport_.detach();
    device_ = hid::pid::Device{};
    st_ = Status{};
    Lock lock(cs_);
    published_.state_valid = false;
    published_.state_reports = 0;
}

void FfbController::handleApply() {
    if (!st_.pid_device || !connected_) {
        return;
    }
    const rc::Config cfg = config_.get();
    hid::pid::Controller ctl(device_, transport_);
    st_.spring_pct = cfg.ffb.enabled ? cfg.ffb.spring_pct : 0;

    if (!ctl.setDeviceGain(static_cast<float>(cfg.ffb.enabled ? cfg.ffb.gain_pct : 0) / 100.0f)) {
        setError("device gain failed");
    }

    if (st_.spring_pct == 0) {
        if (st_.spring_block >= 0 && st_.spring_running) {
            ctl.stopEffect(st_.spring_block);
            st_.spring_running = false;
        }
        J2T_LOGI(TAG, "centring spring off");
        return;
    }
    if (!device_.supportsEffect(hid::pid::kUsageEtSpring) || !device_.hasConditionReport()) {
        setError("device has no spring effect");
        return;
    }
    if (st_.spring_block < 0) {
        uint16_t status = 0;
        st_.spring_block = ctl.createEffect(hid::pid::kUsageEtSpring, &status);
        if (st_.spring_block < 0) {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "spring block load: %s", hid::pid::blockLoadStatusName(status));
            setError(msg);
            return;
        }
    }
    hid::pid::EffectParams e;  // per-axis form: Axes Enable X+Y, one condition block per axis
    e.type = hid::pid::kUsageEtSpring;
    e.duration_ms = 0;  // infinite
    e.gain = 1.0f;
    st_.direction_form = cfg.ffb.direction_form;
    if (st_.direction_form) {
        e.linuxDirectionForm();  // what hid-pidff sends: Direction Enable, direction north
    }
    hid::pid::Condition c;
    c.positive_coeff = static_cast<float>(st_.spring_pct) / 100.0f;
    c.negative_coeff = c.positive_coeff;
    c.dead_band = static_cast<float>(cfg.ffb.deadband_pct) / 100.0f;
    if (!ctl.uploadCondition(st_.spring_block, hid::pid::kUsageEtSpring, e, c) || !ctl.startEffect(st_.spring_block)) {
        setError("spring upload failed");
        return;
    }
    st_.spring_running = true;
    st_.last_error[0] = '\0';
    J2T_LOGI(TAG, "centring spring %u %% on effect block %d (%s form)", st_.spring_pct, st_.spring_block,
             st_.direction_form ? "direction" : "per-axis");
}

void FfbController::handleRumble(uint32_t ms) {
    if (!st_.pid_device || !connected_) {
        return;
    }
    hid::pid::Controller ctl(device_, transport_);
    if (!device_.supportsEffect(hid::pid::kUsageEtSine) || !device_.hasPeriodicReport()) {
        setError("device has no periodic effect");
        return;
    }
    uint16_t status = 0;
    const int block = ctl.createEffect(hid::pid::kUsageEtSine, &status);
    if (block < 0) {
        char msg[48];
        std::snprintf(msg, sizeof(msg), "rumble block load: %s", hid::pid::blockLoadStatusName(status));
        setError(msg);
        return;
    }
    hid::pid::EffectParams e;
    e.duration_ms = ms;
    e.gain = 1.0f;
    e.linuxDirectionForm();  // a vibration has a direction, not per-axis parameters
    hid::pid::Periodic p;
    p.magnitude = 1.0f;
    p.period_ms = 50;
    if (!ctl.uploadPeriodic(block, hid::pid::kUsageEtSine, e, p) || !ctl.startEffect(block)) {
        setError("rumble upload failed");
    } else {
        J2T_LOGI(TAG, "rumble %lu ms on effect block %d", static_cast<unsigned long>(ms), block);
        transport_.delayMs(ms + 50);
        ctl.stopEffect(block);
    }
    ctl.freeEffect(block);
}

}  // namespace app
