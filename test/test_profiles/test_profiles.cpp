// SPDX-License-Identifier: MIT
// Unit tests for the built-in device profiles and the mapping selection on connection.
#include <unity.h>

#include <cstring>
#include <set>
#include <string>

#include "rc/config.hpp"
#include "rc/profiles.hpp"

using namespace rc;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint16_t kSideWinderVid = 0x045E;
constexpr uint16_t kSideWinderPid = 0x001B;
constexpr uint16_t kX52Vid = 0x06A3;
constexpr uint16_t kX52Pid = 0x075C;
constexpr uint16_t kUnknownVid = 0x1234;
constexpr uint16_t kUnknownPid = 0x5678;
}  // namespace

static void test_table_is_consistent() {
    TEST_ASSERT_TRUE(profileCount() >= 1);
    std::set<std::string> names;
    std::set<uint32_t> ids;
    for (std::size_t i = 0; i < profileCount(); ++i) {
        const DeviceProfile& p = profileAt(i);
        TEST_ASSERT_NOT_NULL(p.name);
        TEST_ASSERT_NOT_NULL(p.description);
        TEST_ASSERT_NOT_NULL(p.mapping);
        TEST_ASSERT_TRUE_MESSAGE(names.insert(p.name).second, "duplicate profile name");
        TEST_ASSERT_TRUE_MESSAGE(ids.insert((static_cast<uint32_t>(p.vid) << 16) | p.pid).second, "duplicate VID:PID");
        TEST_ASSERT_TRUE_MESSAGE(std::strcmp(p.name, kGenericProfileName) != 0, "'generic' is reserved");
        for (const char* c = p.name; *c != '\0'; ++c) {
            TEST_ASSERT_TRUE_MESSAGE((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-',
                                     "profile names are lower case, digits and '-'");
        }
        TEST_ASSERT_EQUAL_PTR(&p, findProfile(p.vid, p.pid));
        TEST_ASSERT_EQUAL_PTR(&p, findProfileByName(p.name));
        // Every mapping is valid for the console: channel sources in range, end points sane.
        const MappingConfig m = p.mapping();
        for (std::size_t ch = 0; ch < kMaxChannels; ++ch) {
            const ChannelConfig& c = m.ch[ch];
            if (c.source == SourceType::Axis) {
                TEST_ASSERT_TRUE(c.index < kAxisCount);
            }
            if (c.source == SourceType::Button) {
                TEST_ASSERT_TRUE(c.index < kMaxButtons);
            }
            TEST_ASSERT_TRUE(c.min_us < c.max_us);
            TEST_ASSERT_TRUE(c.failsafe_us >= kUsAbsoluteMin && c.failsafe_us <= kUsAbsoluteMax);
        }
    }
    TEST_ASSERT_NULL(findProfile(kUnknownVid, kUnknownPid));
    TEST_ASSERT_NULL(findProfileByName("nonexistent"));
    TEST_ASSERT_NULL(findProfileByName(nullptr));
    TEST_ASSERT_NULL(findProfileByName(kGenericProfileName));
}

static void test_generic_mapping_is_the_factory_default() {
    TEST_ASSERT_TRUE(sameMapping(defaultConfig().mapping, genericMapping()));
    // The documented factory mapping (docs/configuration.md).
    const MappingConfig m = genericMapping();
    TEST_ASSERT_EQUAL(SourceType::Axis, m.ch[0].source);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::X), m.ch[0].index);
    TEST_ASSERT_FALSE(m.ch[0].invert);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Y), m.ch[1].index);
    TEST_ASSERT_TRUE(m.ch[1].invert);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Slider), m.ch[2].index);
    TEST_ASSERT_TRUE(m.ch[2].invert);
    TEST_ASSERT_EQUAL_UINT16(kUsMin, m.ch[2].failsafe_us);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Rz), m.ch[3].index);
    TEST_ASSERT_EQUAL(SourceType::Button, m.ch[4].source);
    TEST_ASSERT_EQUAL_UINT8(0, m.ch[4].index);
    TEST_ASSERT_EQUAL(SourceType::HatX, m.ch[6].source);
    TEST_ASSERT_EQUAL(SourceType::HatY, m.ch[7].source);
    TEST_ASSERT_EQUAL_UINT8(7, m.ch[13].index);
    TEST_ASSERT_EQUAL(SourceType::None, m.ch[14].source);
    TEST_ASSERT_EQUAL(SourceType::None, m.ch[15].source);
}

static void test_sidewinder_profile_matches_the_generic_mapping() {
    const DeviceProfile* p = findProfile(kSideWinderVid, kSideWinderPid);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_STRING("sidewinder-ffb2", p->name);
    TEST_ASSERT_TRUE(sameMapping(p->mapping(), genericMapping()));
    // A profile identical to the generic mapping is reported under its own name.
    TEST_ASSERT_EQUAL_STRING("sidewinder-ffb2", builtinMappingName(genericMapping()));
}

static void test_same_mapping_compares_every_field() {
    const MappingConfig base = genericMapping();
    TEST_ASSERT_TRUE(sameMapping(base, base));
    MappingConfig m = base;
    m.ch[15].trim_us = 1;
    TEST_ASSERT_FALSE(sameMapping(base, m));
    m = base;
    m.ch[3].expo_pct = 10;
    TEST_ASSERT_FALSE(sameMapping(base, m));
    m = base;
    m.ch[0].invert = !m.ch[0].invert;
    TEST_ASSERT_FALSE(sameMapping(base, m));
    m = base;
    m.ch[9].failsafe_us = 1500;
    TEST_ASSERT_FALSE(sameMapping(base, m));
}

static void test_builtin_mapping_name_detects_custom_mappings() {
    MappingConfig m = genericMapping();
    TEST_ASSERT_NOT_NULL(builtinMappingName(m));
    m.ch[2].deadband_pct = 7;  // any user change makes it custom
    TEST_ASSERT_NULL(builtinMappingName(m));
    for (std::size_t i = 0; i < profileCount(); ++i) {
        const DeviceProfile& p = profileAt(i);
        const char* name = builtinMappingName(p.mapping());
        TEST_ASSERT_NOT_NULL(name);
        // Either its own name, or the name of an identical profile listed earlier.
        TEST_ASSERT_TRUE(sameMapping(
            p.mapping(), findProfileByName(name) != nullptr ? findProfileByName(name)->mapping() : genericMapping()));
    }
}

static void test_unknown_device_keeps_or_restores_the_generic_mapping() {
    // Generic mapping in place: nothing to do.
    ProfileSelection sel = selectMapping(genericMapping(), kUnknownVid, kUnknownPid);
    TEST_ASSERT_NULL(sel.profile);
    TEST_ASSERT_EQUAL_STRING(kGenericProfileName, sel.target_name);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_FALSE(sel.custom_kept);

    // A custom mapping is never replaced, for unknown devices either.
    MappingConfig custom = genericMapping();
    custom.ch[0].expo_pct = 30;
    sel = selectMapping(custom, kUnknownVid, kUnknownPid);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_TRUE(sel.custom_kept);
}

static void test_custom_mapping_is_kept_for_a_profiled_device() {
    MappingConfig custom = genericMapping();
    custom.ch[4].toggle = true;
    const ProfileSelection sel = selectMapping(custom, kSideWinderVid, kSideWinderPid);
    TEST_ASSERT_NOT_NULL(sel.profile);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_TRUE(sel.custom_kept);
}

static void test_switching_between_profiled_devices() {
    // Every pair of distinct built-in mappings: connecting the other device swaps the mapping,
    // reconnecting the same one is a no-op.
    for (std::size_t i = 0; i < profileCount(); ++i) {
        const DeviceProfile& a = profileAt(i);
        for (std::size_t j = 0; j < profileCount(); ++j) {
            const DeviceProfile& b = profileAt(j);
            const ProfileSelection sel = selectMapping(a.mapping(), b.vid, b.pid);
            TEST_ASSERT_EQUAL_PTR(&b, sel.profile);
            TEST_ASSERT_EQUAL_STRING(b.name, sel.target_name);
            TEST_ASSERT_FALSE(sel.custom_kept);
            TEST_ASSERT_EQUAL(!sameMapping(a.mapping(), b.mapping()), sel.apply);
            if (sel.apply) {
                TEST_ASSERT_TRUE(sameMapping(b.mapping(), sel.mapping));
            }
        }
        // From any profile back to an unknown device: the generic mapping returns.
        const ProfileSelection back = selectMapping(a.mapping(), kUnknownVid, kUnknownPid);
        TEST_ASSERT_EQUAL(!sameMapping(a.mapping(), genericMapping()), back.apply);
        if (back.apply) {
            TEST_ASSERT_TRUE(sameMapping(genericMapping(), back.mapping));
        }
    }
}

static void test_saitek_x52_profile() {
    const DeviceProfile* p = findProfile(kX52Vid, kX52Pid);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_STRING("saitek-x52", p->name);
    TEST_ASSERT_EQUAL_PTR(p, findProfileByName("saitek-x52"));
    // The X52 Pro (0762) and the 0255 model have other descriptors: not covered by this row.
    TEST_ASSERT_NULL(findProfile(kX52Vid, 0x0762));
    TEST_ASSERT_NULL(findProfile(kX52Vid, 0x0255));

    const MappingConfig m = p->mapping();
    // AETR: stick X, stick Y (inverted), throttle lever Z (inverted), stick twist Rz.
    TEST_ASSERT_EQUAL(SourceType::Axis, m.ch[0].source);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::X), m.ch[0].index);
    TEST_ASSERT_FALSE(m.ch[0].invert);
    TEST_ASSERT_EQUAL_UINT8(2, m.ch[0].deadband_pct);
    TEST_ASSERT_EQUAL(SourceType::Axis, m.ch[1].source);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Y), m.ch[1].index);
    TEST_ASSERT_TRUE(m.ch[1].invert);
    TEST_ASSERT_EQUAL(SourceType::Axis, m.ch[2].source);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Z), m.ch[2].index);
    TEST_ASSERT_TRUE(m.ch[2].invert);
    TEST_ASSERT_EQUAL_UINT8(0, m.ch[2].deadband_pct);
    TEST_ASSERT_EQUAL_UINT16(kUsMin, m.ch[2].failsafe_us);  // throttle low on failsafe
    TEST_ASSERT_EQUAL(SourceType::Axis, m.ch[3].source);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Rz), m.ch[3].index);
    TEST_ASSERT_FALSE(m.ch[3].invert);
    TEST_ASSERT_EQUAL_UINT8(5, m.ch[3].deadband_pct);
    // Channels 5..16 as in the generic mapping.
    const MappingConfig g = genericMapping();
    for (std::size_t ch = 4; ch < kMaxChannels; ++ch) {
        TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(g.ch[ch].source), static_cast<uint8_t>(m.ch[ch].source));
        TEST_ASSERT_EQUAL_UINT8(g.ch[ch].index, m.ch[ch].index);
        TEST_ASSERT_EQUAL_UINT16(g.ch[ch].failsafe_us, m.ch[ch].failsafe_us);
    }
    TEST_ASSERT_FALSE(sameMapping(m, g));
    TEST_ASSERT_EQUAL_STRING("saitek-x52", builtinMappingName(m));
}

static void test_x52_replaces_the_generic_mapping_and_back() {
    // Factory configuration, X52 plugged in: its profile is applied.
    ProfileSelection sel = selectMapping(defaultConfig().mapping, kX52Vid, kX52Pid);
    TEST_ASSERT_NOT_NULL(sel.profile);
    TEST_ASSERT_TRUE(sel.apply);
    TEST_ASSERT_FALSE(sel.custom_kept);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Axis::Z), sel.mapping.ch[2].index);
    // Then the SideWinder: back to its (generic) mapping.
    sel = selectMapping(sel.mapping, kSideWinderVid, kSideWinderPid);
    TEST_ASSERT_TRUE(sel.apply);
    TEST_ASSERT_TRUE(sameMapping(sel.mapping, genericMapping()));
    // A tuned X52 mapping (expo on the ailerons) survives a reconnection and other sticks.
    MappingConfig tuned = findProfile(kX52Vid, kX52Pid)->mapping();
    tuned.ch[0].expo_pct = 25;
    TEST_ASSERT_FALSE(selectMapping(tuned, kX52Vid, kX52Pid).apply);
    TEST_ASSERT_TRUE(selectMapping(tuned, kSideWinderVid, kSideWinderPid).custom_kept);
}

static void test_pinned_builtin_mapping_is_kept() {
    // The user chose the X52 mapping for a stick without a profile and pinned it.
    const MappingConfig x52 = findProfile(kX52Vid, kX52Pid)->mapping();
    ProfileSelection sel = selectMapping(x52, kUnknownVid, kUnknownPid, true);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_TRUE(sel.pinned_kept);
    TEST_ASSERT_FALSE(sel.custom_kept);
    // Without the pin the same situation reverts to the generic mapping.
    sel = selectMapping(x52, kUnknownVid, kUnknownPid, false);
    TEST_ASSERT_TRUE(sel.apply);
    TEST_ASSERT_FALSE(sel.pinned_kept);
    // A pin on the device's own mapping changes nothing.
    sel = selectMapping(x52, kX52Vid, kX52Pid, true);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_FALSE(sel.pinned_kept);
    // The generic mapping pinned on an X52 stays.
    sel = selectMapping(genericMapping(), kX52Vid, kX52Pid, true);
    TEST_ASSERT_FALSE(sel.apply);
    TEST_ASSERT_TRUE(sel.pinned_kept);
    // A custom mapping is reported as custom, pinned or not.
    MappingConfig custom = x52;
    custom.ch[1].expo_pct = 20;
    sel = selectMapping(custom, kSideWinderVid, kSideWinderPid, true);
    TEST_ASSERT_TRUE(sel.custom_kept);
    TEST_ASSERT_FALSE(sel.pinned_kept);
}

static void test_device_mapping() {
    TEST_ASSERT_TRUE(sameMapping(deviceMapping(kX52Vid, kX52Pid), findProfile(kX52Vid, kX52Pid)->mapping()));
    TEST_ASSERT_TRUE(sameMapping(deviceMapping(kUnknownVid, kUnknownPid), genericMapping()));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_table_is_consistent);
    RUN_TEST(test_generic_mapping_is_the_factory_default);
    RUN_TEST(test_sidewinder_profile_matches_the_generic_mapping);
    RUN_TEST(test_same_mapping_compares_every_field);
    RUN_TEST(test_builtin_mapping_name_detects_custom_mappings);
    RUN_TEST(test_unknown_device_keeps_or_restores_the_generic_mapping);
    RUN_TEST(test_custom_mapping_is_kept_for_a_profiled_device);
    RUN_TEST(test_switching_between_profiled_devices);
    RUN_TEST(test_saitek_x52_profile);
    RUN_TEST(test_x52_replaces_the_generic_mapping_and_back);
    RUN_TEST(test_pinned_builtin_mapping_is_kept);
    RUN_TEST(test_device_mapping);
    return UNITY_END();
}
