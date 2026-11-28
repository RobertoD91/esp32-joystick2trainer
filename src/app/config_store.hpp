// SPDX-License-Identifier: MIT
// Live configuration with NVS persistence.
#pragma once

#include <cstddef>
#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "rc/config.hpp"
#include "rc/config_kv.hpp"
#include "rc/profiles.hpp"

namespace app {

class ConfigStore {
public:
    ConfigStore();

    /// Initialise NVS and load the stored configuration (or the defaults).
    void init();

    /// Copy of the whole live configuration.
    rc::Config get() const;
    /// Replace the live configuration (not persisted until save()).
    void set(const rc::Config& cfg);

    /// Change one key (rc::kv) on the live configuration, under the lock, so that concurrent
    /// writers (console, device profile selection) never undo each other. Not persisted.
    rc::kv::Result setKey(const char* key, const char* value, char* err, std::size_t err_len);

    /// Replace the channel mapping. `pinned` = the user chose it explicitly: automatic profile
    /// selection keeps it (see rc::selectMapping). Not persisted until save().
    void setMapping(const rc::MappingConfig& mapping, bool pinned);
    /// Pinned flag of the live mapping (persisted by save() in its own NVS key).
    bool mappingPinned() const;
    void setMappingPinned(bool pinned);

    /// Choose the mapping for a connected device and apply it, atomically with respect to the
    /// other setters. Returns the decision (sel.apply = the live mapping was replaced).
    rc::ProfileSelection selectDeviceMapping(uint16_t vid, uint16_t pid);

    /// Cheap partial copies for the hot paths.
    void copyMapping(rc::MappingConfig& mapping, bool& log_input) const;
    void copyFailsafe(rc::FailsafeMode& mode, uint32_t& timeout_ms, rc::MappingConfig& mapping) const;
    void copySbus(rc::SbusConfig& sbus) const;
    void copyCppm(rc::CppmConfig& cppm) const;

    /// Persist the live configuration. Returns false on NVS error.
    bool save();
    /// Reload from NVS, discarding unsaved changes. Returns false when nothing is stored.
    bool load();
    /// Restore factory defaults in RAM and erase the stored blob.
    void resetToDefaults();

    bool loadedFromNvs() const { return loaded_from_nvs_; }

private:
    bool readBlob(rc::Config& out);

    bool readPinned();

    mutable SemaphoreHandle_t mutex_ = nullptr;
    rc::Config config_ = rc::defaultConfig();
    bool mapping_pinned_ = false;
    bool loaded_from_nvs_ = false;
};

}  // namespace app
