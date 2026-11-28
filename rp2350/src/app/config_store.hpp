// SPDX-License-Identifier: MIT
// Live configuration with flash persistence (RP2350). Same interface as the ESP32 version
// (src/app/config_store.hpp), with the NVS replaced by two flash sectors used alternately.
#pragma once

#include <cstddef>
#include <cstdint>

#include "pico/critical_section.h"
#include "rc/config.hpp"
#include "rc/config_kv.hpp"
#include "rc/profiles.hpp"

namespace app {

class ConfigStore {
public:
    ConfigStore();

    /// Load the stored configuration (or the defaults). Call on core 0 before starting core 1.
    void init();

    /// Copy of the whole live configuration.
    rc::Config get() const;

    /// Change one key (rc::kv) on the live configuration, under the lock, so that concurrent
    /// writers (console, device profile selection) never undo each other. Not persisted.
    rc::kv::Result setKey(const char* key, const char* value, char* err, std::size_t err_len);

    /// Replace the channel mapping. `pinned` = the user chose it explicitly: automatic profile
    /// selection keeps it (see rc::selectMapping). Not persisted until save().
    void setMapping(const rc::MappingConfig& mapping, bool pinned);
    /// Pinned flag of the live mapping (persisted by save() in the same record).
    bool mappingPinned() const;
    void setMappingPinned(bool pinned);

    /// Choose the mapping for a connected device and apply it, atomically with respect to the
    /// other setters. Returns the decision (sel.apply = the live mapping was replaced).
    rc::ProfileSelection selectDeviceMapping(uint16_t vid, uint16_t pid);

    /// Cheap partial copies for the hot paths (safe from interrupt handlers).
    void copyMapping(rc::MappingConfig& mapping, bool& log_input) const;
    void copyFailsafe(rc::FailsafeMode& mode, uint32_t& timeout_ms, rc::MappingConfig& mapping) const;
    void copySbus(rc::SbusConfig& sbus) const;
    void copyCppm(rc::CppmConfig& cppm) const;

    /// Persist the live configuration and the pin flag in one record. Core 0 only. Returns
    /// false on a flash error (the previous record is then still the valid one).
    bool save();
    /// Reload from flash, discarding unsaved changes. Returns false when nothing is stored.
    bool load();
    /// Restore factory defaults in RAM and erase the stored records.
    void resetToDefaults();

    bool loadedFromFlash() const;

private:
    struct Stored {
        rc::Config config;
        bool pinned = false;
        uint32_t sequence = 0;
        int slot = -1;
    };
    /// The newest valid record of the two slots, or false when neither is valid.
    static bool readLatest(Stored& out);

    mutable critical_section_t cs_;
    rc::Config config_ = rc::defaultConfig();
    bool mapping_pinned_ = false;
    bool loaded_from_flash_ = false;
    // Where the last record lives (-1: none) and its sequence number; core 0 only.
    int last_slot_ = -1;
    uint32_t last_sequence_ = 0;
};

}  // namespace app
