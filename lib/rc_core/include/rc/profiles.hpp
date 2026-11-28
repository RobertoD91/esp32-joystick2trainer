// SPDX-License-Identifier: MIT
// Built-in device profiles: a default channel mapping per known joystick, selected by USB
// VID:PID when the device is connected. Unknown devices get the generic mapping. A mapping the
// user has customised (one that matches no built-in mapping), or a built-in one the user chose
// explicitly ("pinned"), is never replaced automatically.
#pragma once

#include <cstddef>
#include <cstdint>

#include "rc/mapping.hpp"

namespace rc {

struct DeviceProfile {
    uint16_t vid;
    uint16_t pid;
    /// Short identifier used by the console (`profile apply <name>`), lower case, no spaces.
    const char* name;
    /// Human readable device name.
    const char* description;
    /// Builds the channel mapping of this profile.
    MappingConfig (*mapping)();
};

/// Name of the generic mapping used for devices without a profile.
constexpr const char* kGenericProfileName = "generic";

/// Mapping for devices without a profile: AETR on X, Y (inverted), Slider (inverted), Rz, then
/// buttons and the hat. It is also the factory default stored in rc::Config.
MappingConfig genericMapping();

/// Number of built-in profiles and indexed access (stable order).
std::size_t profileCount();
const DeviceProfile& profileAt(std::size_t index);

/// Profile for a USB device, or nullptr when there is none.
const DeviceProfile* findProfile(uint16_t vid, uint16_t pid);
/// Profile by name, or nullptr. "generic" is not a profile (use genericMapping()).
const DeviceProfile* findProfileByName(const char* name);

/// Field-by-field comparison (MappingConfig has padding, memcmp is not reliable).
bool sameMapping(const MappingConfig& a, const MappingConfig& b);

/// Name of the built-in mapping (a profile name or "generic") equal to `mapping`, or nullptr
/// when the mapping is custom.
const char* builtinMappingName(const MappingConfig& mapping);

/// What to do with the live mapping when a device is connected.
struct ProfileSelection {
    /// Profile of the connected device, nullptr when it has none (generic mapping).
    const DeviceProfile* profile = nullptr;
    /// Name of the mapping the device should use ("generic" when it has no profile).
    const char* target_name = kGenericProfileName;
    /// The live mapping is custom: it is kept even though it differs from the target.
    bool custom_kept = false;
    /// The live mapping is a built-in one the user pinned: it is kept although it differs.
    bool pinned_kept = false;
    /// Replace the live mapping with `mapping`.
    bool apply = false;
    MappingConfig mapping{};
};

/// Decide the mapping for a newly connected device. The live mapping is replaced only when it
/// is one of the built-in mappings (generic or any profile), differs from the device's and is
/// not `pinned` (chosen explicitly by the user).
ProfileSelection selectMapping(const MappingConfig& current, uint16_t vid, uint16_t pid, bool pinned = false);

/// The mapping a device should use: its profile's, or the generic one.
MappingConfig deviceMapping(uint16_t vid, uint16_t pid);

}  // namespace rc
