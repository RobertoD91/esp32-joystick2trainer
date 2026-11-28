// SPDX-License-Identifier: MIT
#include "rc/config.hpp"

#include <cstring>

#include "rc/profiles.hpp"

namespace rc {

Config defaultConfig() {
    Config cfg;
    cfg.cppm.wave.channels = J2T_CPPM_CHANNELS;
    cfg.cppm.wave.frame_us = J2T_CPPM_FRAME_US;

    // AETR-style generic mapping (see rc/profiles.hpp). Devices with a built-in profile get
    // theirs on connection as long as the live mapping is not customised.
    cfg.mapping = genericMapping();
    return cfg;
}

const char* failsafeModeName(FailsafeMode mode) {
    switch (mode) {
        case FailsafeMode::Stop:
            return "stop";
        case FailsafeMode::Hold:
            return "hold";
        case FailsafeMode::Preset:
            return "preset";
    }
    return "?";
}

bool failsafeModeFromName(const char* name, FailsafeMode& out) {
    if (name == nullptr) {
        return false;
    }
    if (std::strcmp(name, "stop") == 0) {
        out = FailsafeMode::Stop;
        return true;
    }
    if (std::strcmp(name, "hold") == 0) {
        out = FailsafeMode::Hold;
        return true;
    }
    if (std::strcmp(name, "preset") == 0) {
        out = FailsafeMode::Preset;
        return true;
    }
    return false;
}

}  // namespace rc
