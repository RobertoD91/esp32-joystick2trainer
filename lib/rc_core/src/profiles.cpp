// SPDX-License-Identifier: MIT
#include "rc/profiles.hpp"

#include <cstring>

namespace rc {

namespace {

ChannelConfig axisChannel(Axis axis, bool invert = false) {
    ChannelConfig c;
    c.source = SourceType::Axis;
    c.index = static_cast<uint8_t>(axis);
    c.invert = invert;
    c.deadband_pct = 2;
    return c;
}

ChannelConfig throttleChannel(Axis axis, bool invert) {
    ChannelConfig c = axisChannel(axis, invert);
    c.failsafe_us = kUsMin;  // throttle low when the stick is gone
    return c;
}

ChannelConfig buttonChannel(uint8_t button_index, bool toggle = false) {
    ChannelConfig c;
    c.source = SourceType::Button;
    c.index = button_index;
    c.toggle = toggle;
    c.failsafe_us = kUsMin;
    return c;
}

ChannelConfig hatChannel(SourceType type) {
    ChannelConfig c;
    c.source = type;
    return c;
}

/// Channels 5..14 shared by the profiles: two buttons, the hat, six more buttons.
void fillAuxChannels(MappingConfig& m) {
    m.ch[4] = buttonChannel(0);
    m.ch[5] = buttonChannel(1);
    m.ch[6] = hatChannel(SourceType::HatX);
    m.ch[7] = hatChannel(SourceType::HatY);
    for (uint8_t i = 0; i < 6; ++i) {
        m.ch[8 + i] = buttonChannel(static_cast<uint8_t>(2 + i));
    }
    // Channels 15 and 16 stay unassigned (centre).
}

MappingConfig sideWinderFfb2Mapping() {
    // AETR. HID Y grows when the stick is pulled back, RC elevator grows when pushed forward:
    // invert. The SideWinder throttle lever reports 0 when pushed fully forward: invert too.
    // Twist (Rz) is the rudder. Buttons: 1 trigger, 2 thumb, then the hat and buttons 3..8.
    MappingConfig m;
    m.ch[0] = axisChannel(Axis::X);
    m.ch[1] = axisChannel(Axis::Y, true);
    m.ch[2] = throttleChannel(Axis::Slider, true);
    m.ch[3] = axisChannel(Axis::Rz);
    fillAuxChannels(m);
    return m;
}

MappingConfig saitekX52Mapping() {
    // Saitek X52 (06A3:075C, also sold under the Logitech brand with the same PID and the same
    // 119-byte descriptor). Report: X/Y 11 bit (stick roll/pitch), Rz 10 bit (stick twist),
    // Z 8 bit (throttle lever), Rx/Ry (throttle rotaries), Slider (throttle thumb slider).
    // Directions as in the Saitek-X52-PPM project (X52 to RC PPM): Y and the throttle report 0
    // when pushed forward, so both are inverted; X and the twist are not.
    // Dead bands: the twist is the noisy axis of the X52 (that project uses about 5 % of half
    // travel), the throttle lever has no centre and gets none.
    // Buttons: 1 trigger (first stage), 2 FIRE, 3 A, 4 B, 5 C, 6 pinkie, 7 D, 8 E; the hat is
    // the stick's 8-way POV. Rx, Ry, Slider and the other buttons stay free for `set chN.src`.
    MappingConfig m;
    m.ch[0] = axisChannel(Axis::X);
    m.ch[1] = axisChannel(Axis::Y, true);
    m.ch[2] = throttleChannel(Axis::Z, true);
    m.ch[2].deadband_pct = 0;
    m.ch[3] = axisChannel(Axis::Rz);
    m.ch[3].deadband_pct = 5;
    fillAuxChannels(m);
    return m;
}

constexpr DeviceProfile kProfiles[] = {
    {0x045E, 0x001B, "sidewinder-ffb2", "Microsoft SideWinder Force Feedback 2", &sideWinderFfb2Mapping},
    {0x06A3, 0x075C, "saitek-x52", "Saitek X52 Flight Control System", &saitekX52Mapping},
};

constexpr std::size_t kProfileCount = sizeof(kProfiles) / sizeof(kProfiles[0]);

bool sameChannel(const ChannelConfig& a, const ChannelConfig& b) {
    return a.source == b.source && a.index == b.index && a.invert == b.invert && a.toggle == b.toggle &&
           a.deadband_pct == b.deadband_pct && a.expo_pct == b.expo_pct && a.min_us == b.min_us &&
           a.max_us == b.max_us && a.trim_us == b.trim_us && a.failsafe_us == b.failsafe_us;
}

}  // namespace

MappingConfig genericMapping() {
    // The generic mapping is the SideWinder's: a 4-axis stick with X/Y, a throttle slider and a
    // twist rudder is the most common HID flight stick layout.
    return sideWinderFfb2Mapping();
}

std::size_t profileCount() {
    return kProfileCount;
}

const DeviceProfile& profileAt(std::size_t index) {
    return kProfiles[index < kProfileCount ? index : 0];
}

const DeviceProfile* findProfile(uint16_t vid, uint16_t pid) {
    for (const DeviceProfile& p : kProfiles) {
        if (p.vid == vid && p.pid == pid) {
            return &p;
        }
    }
    return nullptr;
}

const DeviceProfile* findProfileByName(const char* name) {
    if (name == nullptr) {
        return nullptr;
    }
    for (const DeviceProfile& p : kProfiles) {
        if (std::strcmp(p.name, name) == 0) {
            return &p;
        }
    }
    return nullptr;
}

bool sameMapping(const MappingConfig& a, const MappingConfig& b) {
    for (std::size_t i = 0; i < kMaxChannels; ++i) {
        if (!sameChannel(a.ch[i], b.ch[i])) {
            return false;
        }
    }
    return true;
}

const char* builtinMappingName(const MappingConfig& mapping) {
    // Profiles first: a profile identical to the generic mapping reports its own name.
    for (const DeviceProfile& p : kProfiles) {
        if (sameMapping(mapping, p.mapping())) {
            return p.name;
        }
    }
    if (sameMapping(mapping, genericMapping())) {
        return kGenericProfileName;
    }
    return nullptr;
}

MappingConfig deviceMapping(uint16_t vid, uint16_t pid) {
    const DeviceProfile* p = findProfile(vid, pid);
    return p != nullptr ? p->mapping() : genericMapping();
}

ProfileSelection selectMapping(const MappingConfig& current, uint16_t vid, uint16_t pid, bool pinned) {
    ProfileSelection sel;
    sel.profile = findProfile(vid, pid);
    sel.target_name = sel.profile != nullptr ? sel.profile->name : kGenericProfileName;
    const MappingConfig target = deviceMapping(vid, pid);
    if (sameMapping(current, target)) {
        return sel;  // already in place
    }
    if (builtinMappingName(current) == nullptr) {
        sel.custom_kept = true;  // the user's own mapping wins
        return sel;
    }
    if (pinned) {
        sel.pinned_kept = true;  // a built-in mapping the user chose on purpose
        return sel;
    }
    sel.apply = true;
    sel.mapping = target;
    return sel;
}

}  // namespace rc
