// SPDX-License-Identifier: MIT
#include "app/usb_joystick.hpp"

#include <cstring>

#include "app/config_store.hpp"
#include "app/ffb.hpp"
#include "app/input_hub.hpp"
#include "app/usb_host.hpp"
#include "platform.hpp"
#include "rc/profiles.hpp"
#include "tusb.h"
#include "usb_port.h"

namespace app {

using platform::Lock;

namespace {
const char* TAG = "usb";
UsbJoystick* g_usb = nullptr;

// A joystick that fails this many interrupt IN transfers in a row (no answer at all or a STALL,
// not the NAK of "nothing new" nor a zero-length packet) is treated as unplugged. Pico-PIO-USB
// 0.7.3 reports a failed transfer after 3 failed polls, so this is about 12 polling intervals:
// 12-120 ms for joysticks polled every 1-10 ms. NAKs are not failures, so a stick idle for
// hours never trips it.
constexpr uint32_t kLostAfterFailedTransfers = 4;
// Failures further apart than this do not add up (isolated glitches over a long idle period).
// An unplugged device fails every 3 polls, at most 3 x 256 ms apart, so the streak is kept.
constexpr int64_t kFailureStreakGapUs = 1000000;
// How long the USB-A port may look occupied without any device being configured before the
// enumeration is retried; also how long a joystick dropped behind a hub may stay mounted
// before the hub is taken for gone.
constexpr int64_t kPortRetryUs = 3000000;
// With no joystick active, a device left on the port is checked this often (GET_STATUS), and
// dropped after this many unanswered checks in a row.
constexpr int64_t kProbePeriodUs = 2000000;
constexpr uint32_t kProbeFailures = 2;
// How long a hub must be seen polled again before another "hub no longer polled" reset is
// allowed (see watchPort()).
constexpr int64_t kHubHealthyUs = 3000000;
}  // namespace

UsbJoystick::UsbJoystick(InputHub& hub, ConfigStore& config) : hub_(hub), config_(config) {
    platform::initLock(cs_);
}

void UsbJoystick::start() {
    g_usb = this;
    usbhost::start();
    J2T_LOGI(TAG, "USB host ready on the USB-A port, waiting for a joystick");
}

void UsbJoystick::poll() {
    tuh_task();
    if (reset_port_) {
        // The joystick stopped answering without the port seeing an unplug (see watchPort()).
        reset_port_ = false;
        resetPort("joystick gone");
    }
    watchPort();
    if (daddr_ == 0 || !enumerated_) {
        return;
    }
    const uint32_t generation = generation_;
    const uint8_t daddr = daddr_;
    if (strings_pending_) {
        strings_pending_ = false;
        char manufacturer[sizeof(DeviceInfo::manufacturer)];
        char product[sizeof(DeviceInfo::product)];
        // Blocking (runs tuh_task): the device may be unplugged meanwhile.
        usbhost::readStrings(daddr, manufacturer, sizeof(manufacturer), product, sizeof(product));
        if (generation != generation_) {
            return;
        }
        DeviceInfo info = deviceInfo();
        std::memcpy(info.manufacturer, manufacturer, sizeof(info.manufacturer));
        std::memcpy(info.product, product, sizeof(info.product));
        publish(info, active_slot_);
        J2T_LOGI(TAG, "device %04X:%04X \"%s\" / \"%s\"", info.vid, info.pid, info.manufacturer, info.product);
    }
    if (ffb_pending_ && generation == generation_) {
        ffb_pending_ = false;
        if (ffb_ != nullptr) {
            ffb_->onDeviceReady(daddr_, idx_, itf_num_, has_out_endpoint_, descriptors_[active_slot_]);
        }
    }
}

// The Waveshare RP2350-USB-A has a 1.5 kOhm pull-up on D+ of its USB-A port (R13, for using
// that port as a device). Unless it is removed, the port always looks occupied by a full-speed
// device: unplugging produces no disconnect event and plugging in no connect event. Fallbacks
// keep the board usable and safe in that state:
//  - a joystick whose transfers keep failing is dropped (onReport), so the outputs go to
//    failsafe instead of repeating the last values; directly on the port, the port is reset;
//  - a joystick dropped behind a hub that the hub never reports as unplugged means the hub
//    itself is gone: the port is reset;
//  - with no joystick active, a device still on the port (not a hub) is checked with
//    GET_STATUS and the port is reset when it stops answering;
//  - while the port looks occupied but no device is configured, the enumeration is retried
//    every few seconds, so a joystick plugged in later is still found (full-speed devices
//    only: a low-speed device cannot signal its speed against that pull-up).
//  - with no joystick active, a hub on the port that TinyUSB no longer polls (it stops after
//    one failed status transfer, which is also what an unplugged hub looks like with R13) is
//    reset, without sending it any request (that could collide with the hub driver's own);
//  - with no joystick active, a device that was configured but never finished enumerating (a
//    class driver step failed, e.g. reading its report descriptor) is reset.
// The last two are done once, and again only after things looked healthy (a hub polled for a
// while, a joystick in use, the port seen empty), so a device that fails the same way every
// time is not reset in a loop. Some of the stuck states are also reached with R13
// removed (a hub's status poll failing once, an enumeration behind a hub that was pulled out).
void UsbJoystick::resetPort(const char* why) {
    J2T_LOGW(TAG, "resetting the USB-A port (%s)", why);
    j2t_usb_port_remove();
    port_idle_since_us_ = platform::nowUs();
    probe_failures_ = 0;
    dropped_daddr_ = 0;
    hub_idle_since_us_ = -1;
    hub_busy_since_us_ = -1;
    stalled_since_us_ = -1;
}

void UsbJoystick::clearRecoveryState() {
    hub_idle_since_us_ = -1;
    hub_busy_since_us_ = -1;
    stalled_since_us_ = -1;
    hub_reset_spent_ = false;
    stall_reset_spent_ = false;
}

void UsbJoystick::watchPort() {
    const int64_t now = platform::nowUs();
    if (now < next_port_check_us_) {
        return;
    }
    next_port_check_us_ = now + 500000;
    if (!j2t_usb_port_occupied()) {
        port_idle_since_us_ = -1;
        probe_failures_ = 0;
        dropped_daddr_ = 0;
        clearRecoveryState();
        return;
    }
    bool configured = false;
    bool stalled = false;     // a device configured whose enumeration never completed
    uint8_t root_device = 0;  // the device directly on the port, if it is configured
    for (uint8_t daddr = 1; daddr <= CFG_TUH_DEVICE_MAX + CFG_TUH_HUB; ++daddr) {
        if (tuh_mounted(daddr)) {
            configured = true;
            if (j2t_usb_hub_addr(daddr) == 0) {
                root_device = daddr;
            }
            // tuh_mount_cb comes for every device once all its interfaces are set up, also
            // for those no driver takes; hubs get none.
            if (daddr <= j2t_usb_max_device_addr() && (mount_seen_ & (1u << daddr)) == 0) {
                stalled = true;
            }
        }
    }

    if (configured) {
        port_idle_since_us_ = -1;
        if (daddr_ != 0) {
            // The active joystick's own transfers tell when it goes away.
            probe_failures_ = 0;
            dropped_daddr_ = 0;
            hub_idle_since_us_ = -1;
            hub_busy_since_us_ = -1;
            stalled_since_us_ = -1;
            return;
        }
        if (dropped_daddr_ != 0) {
            if (!tuh_mounted(dropped_daddr_)) {
                dropped_daddr_ = 0;  // the hub reported the unplug itself
            } else if (now - dropped_at_us_ >= kPortRetryUs) {
                resetPort("hub gone");
                return;
            }
        }
        if (!stalled) {
            stalled_since_us_ = -1;
        } else if (stalled_since_us_ < 0) {
            stalled_since_us_ = now;
        } else if (now - stalled_since_us_ >= kPortRetryUs && !stall_reset_spent_) {
            stall_reset_spent_ = true;
            resetPort("a device never finished enumerating");
            return;
        }
        if (root_device > j2t_usb_max_device_addr()) {
            // A hub. TinyUSB keeps a transfer pending on its status endpoint while it polls it;
            // it does not while it enumerates a device behind it (a USB event in the last few
            // seconds restarts the wait) and never again after one failed status transfer.
            if (j2t_usb_in_endpoint_busy(root_device)) {
                hub_idle_since_us_ = -1;
                if (hub_busy_since_us_ < 0) {
                    hub_busy_since_us_ = now;
                } else if (now - hub_busy_since_us_ >= kHubHealthyUs) {
                    hub_reset_spent_ = false;
                }
            } else {
                hub_busy_since_us_ = -1;
                if (hub_idle_since_us_ < 0) {
                    hub_idle_since_us_ = now;
                } else if (now - hub_idle_since_us_ >= kPortRetryUs && !hub_reset_spent_) {
                    hub_reset_spent_ = true;
                    resetPort("hub no longer polled");
                    return;
                }
            }
        } else {
            hub_idle_since_us_ = -1;
            hub_busy_since_us_ = -1;
        }
        if (root_device != 0 && root_device <= j2t_usb_max_device_addr() && now >= next_probe_us_) {
            next_probe_us_ = now + kProbePeriodUs;
            uint8_t status[2];
            // Blocking (runs tuh_task): fine here, no joystick and no force feedback is active.
            if (usbhost::controlTransfer(root_device, 0x80, TUSB_REQ_GET_STATUS, 0, 0, status, sizeof(status), nullptr,
                                         200)) {
                probe_failures_ = 0;
            } else if (++probe_failures_ >= kProbeFailures && tuh_mounted(root_device)) {
                resetPort("device on the port stopped answering");
            }
        }
        return;
    }

    // Occupied, nothing configured.
    if (port_idle_since_us_ < 0) {
        port_idle_since_us_ = now;
        return;
    }
    if (now - port_idle_since_us_ < kPortRetryUs) {
        return;
    }
    if (!port_retry_logged_) {
        port_retry_logged_ = true;
        J2T_LOGW(TAG,
                 "USB-A port occupied but no device answers: retrying the enumeration every %u s (normal with R13 "
                 "fitted and no joystick, see the RP2350 README)",
                 static_cast<unsigned>(kPortRetryUs / 1000000));
    }
    j2t_usb_port_remove();
    j2t_usb_port_attach();
    port_idle_since_us_ = now;
}

void UsbJoystick::publish(const DeviceInfo& info, int slot) {
    Lock lock(cs_);
    info_ = info;
    active_slot_ = slot;
}

DeviceInfo UsbJoystick::deviceInfo() const {
    Lock lock(cs_);
    return info_;
}

bool UsbJoystick::snapshot(DeviceInfo& info, hid::ParsedDescriptor& descriptor, hid::JoystickDecoder& decoder) const {
    Lock lock(cs_);
    info = info_;
    if (!info_.valid) {
        return false;
    }
    // The input side only (what the console shows): the whole descriptor is about 11 KB, too
    // much to copy with interrupts off.
    const hid::ParsedDescriptor& src = descriptors_[active_slot_];
    descriptor.fields = src.fields;
    descriptor.field_count = src.field_count;
    descriptor.uses_report_ids = src.uses_report_ids;
    descriptor.application_usage_page = src.application_usage_page;
    descriptor.application_usage = src.application_usage;
    decoder = decoders_[active_slot_];
    return true;
}

void UsbJoystick::onHidMount(uint8_t daddr, uint8_t idx, const uint8_t* desc, uint16_t desc_len) {
    const uint8_t protocol = tuh_hid_interface_protocol(daddr, idx);
    tuh_itf_info_t itf = {};
    tuh_hid_itf_get_info(daddr, idx, &itf);
    J2T_LOGI(TAG, "HID interface connected: addr %u iface %u subclass %u proto %u", daddr, itf.desc.bInterfaceNumber,
             itf.desc.bInterfaceSubClass, protocol);

    if (daddr_ != 0) {
        J2T_LOGW(TAG, "a joystick is already active, ignoring the new interface");
        return;
    }
    if (protocol != HID_ITF_PROTOCOL_NONE) {
        J2T_LOGI(TAG, "boot keyboard/mouse interface, not a joystick: ignored");
        return;
    }
    if (desc == nullptr || desc_len == 0) {
        J2T_LOGE(TAG, "report descriptor not available (larger than %u bytes?): interface ignored",
                 static_cast<unsigned>(CFG_TUH_ENUMERATION_BUFSIZE));
        return;
    }

    // Parse into the slot the console cannot read, publish only when it is complete.
    const int slot = 1 - active_slot_;
    hid::ParsedDescriptor& descriptor = descriptors_[slot];
    hid::JoystickDecoder& decoder = decoders_[slot];
    DeviceInfo info;
    tuh_vid_pid_get(daddr, &info.vid, &info.pid);
    info.interface = itf.desc.bInterfaceNumber;
    info.descriptor_len = desc_len;
    info.parse_result = hid::parse(desc, desc_len, descriptor);
    J2T_LOGI(TAG, "report descriptor: %u bytes, %u input fields, parse: %s", static_cast<unsigned>(desc_len),
             static_cast<unsigned>(descriptor.field_count), hid::parseResultName(info.parse_result));
    if (info.parse_result != hid::ParseResult::Ok && info.parse_result != hid::ParseResult::TooManyFields) {
        return;
    }
    if (!decoder.configure(descriptor)) {
        J2T_LOGW(TAG, "interface has no axes/buttons/hat usable as a joystick: ignored");
        return;
    }
    for (std::size_t i = 0; i < rc::kAxisCount; ++i) {
        const auto& b = decoder.axisBinding(static_cast<rc::Axis>(i));
        if (b.present) {
            J2T_LOGI(TAG, "  axis %-11s report %u bits %3u..%-3u range %ld..%ld",
                     rc::axisName(static_cast<rc::Axis>(i)), b.field.report_id, b.field.bit_offset,
                     b.field.bit_offset + b.field.bit_size - 1, static_cast<long>(b.field.logical_min),
                     static_cast<long>(b.field.logical_max));
        }
    }
    if (decoder.hatBinding().present) {
        J2T_LOGI(TAG, "  hat switch present");
    }
    J2T_LOGI(TAG, "  %u buttons", static_cast<unsigned>(decoder.buttonCount()));

    // Adopt it. The profile is chosen before the first report, so that it is already mapped
    // with the device's channel mapping.
    daddr_ = daddr;
    idx_ = idx;
    itf_num_ = itf.desc.bInterfaceNumber;
    has_out_endpoint_ = itf.desc.bNumEndpoints >= 2;  // HID: interrupt IN, optional interrupt OUT
    enumerated_ = false;
    strings_pending_ = true;
    ffb_pending_ = true;
    failed_transfers_ = 0;
    ++generation_;
    clearRecoveryState();
    state_ = rc::InputState{};
    info.valid = true;
    applyProfile(info);
    publish(info, slot);
    hub_.onConnected();

    // TinyUSB has already sent SET_IDLE 0 while configuring the interface. Start polling the
    // interrupt IN endpoint.
    if (!tuh_hid_receive_report(daddr, idx)) {
        J2T_LOGE(TAG, "could not start receiving reports");
    }
}

void UsbJoystick::applyProfile(DeviceInfo& info) {
    const rc::ProfileSelection sel = config_.selectDeviceMapping(info.vid, info.pid);
    info.profile = sel.profile != nullptr ? sel.profile->name : nullptr;
    if (sel.profile != nullptr) {
        J2T_LOGI(TAG, "built-in profile '%s' (%s)", sel.profile->name, sel.profile->description);
    }
    if (sel.apply) {
        J2T_LOGI(TAG, "channel mapping '%s' applied (RAM only, 'save' to keep it)", sel.target_name);
    } else if (sel.custom_kept) {
        J2T_LOGW(TAG, "custom channel mapping kept; 'profile apply' loads the '%s' mapping for this device",
                 sel.target_name);
    } else if (sel.pinned_kept) {
        J2T_LOGW(TAG, "pinned channel mapping kept; 'profile auto' switches to the '%s' mapping for this device",
                 sel.target_name);
    } else {
        J2T_LOGI(TAG, "channel mapping '%s' already active", sel.target_name);
    }
}

void UsbJoystick::onDeviceMounted(uint8_t daddr) {
    port_retry_logged_ = false;
    if (daddr < 32) {
        mount_seen_ |= 1u << daddr;
    }
    // An enumeration completed: a hub that was not polled meanwhile was busy with it.
    hub_idle_since_us_ = -1;
    if (daddr == daddr_) {
        enumerated_ = true;  // poll() may now use the control pipe
    }
}

void UsbJoystick::onDeviceUnmounted(uint8_t daddr) {
    if (daddr < 32) {
        mount_seen_ &= ~(1u << daddr);
    }
    hub_idle_since_us_ = -1;
    J2T_LOGI(TAG, "USB device %u removed", daddr);
}

void UsbJoystick::onReport(uint8_t daddr, uint8_t idx, const uint8_t* report, uint16_t len) {
    if (daddr != daddr_ || idx != idx_) {
        return;  // not the joystick (never armed, but be safe)
    }
    // TinyUSB's HID driver reports failed transfers here too, with no data and without the
    // result code; the wrapper in usb_port.c keeps it. A zero-length packet is a success: some
    // devices send one instead of a NAK when they have nothing new.
    const bool failed = j2t_usb_hid_xfer_failed();
    if (failed) {
        const int64_t now = platform::nowUs();
        if (now - last_failure_us_ > kFailureStreakGapUs) {
            failed_transfers_ = 0;
        }
        last_failure_us_ = now;
        // No answer, or a STALL: TinyUSB never clears a halted endpoint, so a STALLed joystick
        // would deliver nothing until it is enumerated again either.
        if (++failed_transfers_ >= kLostAfterFailedTransfers) {
            J2T_LOGW(TAG, "joystick stopped answering: treated as unplugged");
            const bool on_root_port = j2t_usb_hub_addr(daddr) == 0;
            dropActive();
            if (on_root_port) {
                reset_port_ = true;  // done in poll(), outside this callback
            } else {
                // Behind a hub, the hub normally reports the unplug itself; watchPort() resets
                // the port if it does not (the hub is gone too).
                dropped_daddr_ = daddr;
                dropped_at_us_ = platform::nowUs();
            }
            return;  // not re-armed
        }
    } else {
        failed_transfers_ = 0;
    }
    if (!failed && len > 0 && decoders_[active_slot_].decode(report, len, state_)) {
        hub_.onInput(state_);
    } else if (!failed && len > 0) {
        ++rejected_reports_;
        if (ffb_ != nullptr) {
            ffb_->onInputReport(report, len);  // e.g. the PID state report
        }
    }
    if (!tuh_hid_receive_report(daddr, idx)) {
        J2T_LOGW(TAG, "could not re-arm the report endpoint");
    }
}

void UsbJoystick::dropActive() {
    daddr_ = 0;
    enumerated_ = false;
    strings_pending_ = false;
    ffb_pending_ = false;
    ++generation_;
    {
        Lock lock(cs_);
        info_.valid = false;
    }
    hub_.onDisconnected();
    if (ffb_ != nullptr) {
        ffb_->onDeviceGone();
    }
}

void UsbJoystick::onHidUnmount(uint8_t daddr, uint8_t idx) {
    const bool was_active = (daddr_ != 0 && daddr == daddr_ && idx == idx_);
    if (was_active) {
        dropActive();
    }
    J2T_LOGI(TAG, "HID interface disconnected%s", was_active ? " (active joystick)" : "");
}

}  // namespace app

// ------------------------------------------------------------------------- TinyUSB callbacks

extern "C" {

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, const uint8_t* report_desc, uint16_t desc_len) {
    if (app::g_usb != nullptr) {
        app::g_usb->onHidMount(dev_addr, idx, report_desc, desc_len);
    }
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
    if (app::g_usb != nullptr) {
        app::g_usb->onHidUnmount(dev_addr, idx);
    }
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx, const uint8_t* report, uint16_t len) {
    if (app::g_usb != nullptr) {
        app::g_usb->onReport(dev_addr, idx, report, len);
    }
}

void tuh_hid_report_sent_cb(uint8_t dev_addr, uint8_t idx, const uint8_t* report, uint16_t len) {
    (void)report;
    usbhost::onHidReportSent(dev_addr, idx, j2t_usb_hid_xfer_failed() ? 0 : len);
}

void tuh_mount_cb(uint8_t dev_addr) {
    if (app::g_usb != nullptr) {
        app::g_usb->onDeviceMounted(dev_addr);
    }
}

void tuh_umount_cb(uint8_t dev_addr) {
    if (app::g_usb != nullptr) {
        app::g_usb->onDeviceUnmounted(dev_addr);
    }
}

}  // extern "C"
