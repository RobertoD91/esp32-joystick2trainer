// SPDX-License-Identifier: MIT
#include "app/config_store.hpp"

#include <cstring>

#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"
#include "platform.hpp"
#include "rc/profiles.hpp"

namespace app {

using platform::Lock;

namespace {

const char* TAG = "config";

// Two sectors near the end of the 2 MB flash, written alternately: a save never erases the
// record it replaces, so a power loss during 'save' keeps the previous configuration.
// The very last sector is left alone: on A2 silicon (erratum RP2350-E10) copying a UF2 file
// to the bootloader drive erases it, because of the workaround block picotool adds to every
// UF2 built with PICO_RP2350_A2_SUPPORTED (the default for this board). Units with A2 chips
// are in circulation.
constexpr uint32_t kSlotCount = 2;
constexpr uint32_t kFirstSlotOffset = PICO_FLASH_SIZE_BYTES - (kSlotCount + 1) * FLASH_SECTOR_SIZE;
constexpr uint32_t kMagic = 0x4354324Au;  // "J2TC"
constexpr uint32_t kFlagPinned = 1u << 0;

struct Record {
    uint32_t magic;
    uint32_t sequence;  ///< Incremented by every save; the higher valid one wins.
    uint32_t size;      ///< sizeof(rc::Config) of the firmware that wrote it.
    uint32_t flags;     ///< kFlagPinned: the mapping was chosen with 'profile apply <name>'.
    rc::Config config;
    uint32_t crc;  ///< CRC-32 of all the bytes above.
};

constexpr std::size_t kProgramSize = (sizeof(Record) + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE * FLASH_PAGE_SIZE;
static_assert(kProgramSize <= FLASH_SECTOR_SIZE, "configuration record larger than a flash sector");

// Flash programming source buffer (must be in RAM, sized in whole pages).
alignas(4) uint8_t g_program_buffer[kProgramSize];

uint32_t crc32(const uint8_t* data, std::size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

uint32_t slotOffset(int slot) {
    return kFirstSlotOffset + static_cast<uint32_t>(slot) * FLASH_SECTOR_SIZE;
}

const Record* slotRecord(int slot) {
    return reinterpret_cast<const Record*>(XIP_BASE + slotOffset(slot));
}

}  // namespace

ConfigStore::ConfigStore() {
    platform::initLock(cs_);
}

bool ConfigStore::readLatest(Stored& out) {
    bool found = false;
    for (int slot = 0; slot < static_cast<int>(kSlotCount); ++slot) {
        const uint8_t* raw = reinterpret_cast<const uint8_t*>(slotRecord(slot));
        Record r;
        std::memcpy(&r, raw, sizeof(r));
        if (r.magic != kMagic) {
            continue;  // erased or never written
        }
        if (r.crc != crc32(raw, offsetof(Record, crc))) {
            J2T_LOGW(TAG, "stored configuration in slot %d is damaged (CRC mismatch): ignored", slot);
            continue;
        }
        if (r.size != sizeof(rc::Config) || r.config.version != rc::kConfigVersion) {
            // Only layouts of this firmware exist on the RP2350 so far; a future layout change
            // will need the prefix migration of the ESP32 store (src/app/config_store.cpp).
            J2T_LOGW(TAG, "stored configuration ignored (version %lu, %lu bytes; expected %lu, %u bytes)",
                     static_cast<unsigned long>(r.config.version), static_cast<unsigned long>(r.size),
                     static_cast<unsigned long>(rc::kConfigVersion), static_cast<unsigned>(sizeof(rc::Config)));
            continue;
        }
        // Sequence numbers only grow; compare with wrap-around in mind.
        if (!found || static_cast<int32_t>(r.sequence - out.sequence) > 0) {
            out.config = r.config;
            out.pinned = (r.flags & kFlagPinned) != 0;
            out.sequence = r.sequence;
            out.slot = slot;
            found = true;
        }
    }
    return found;
}

void ConfigStore::init() {
    Stored stored;
    if (readLatest(stored)) {
        {
            Lock lock(cs_);
            config_ = stored.config;
            mapping_pinned_ = stored.pinned;
            loaded_from_flash_ = true;
        }
        last_slot_ = stored.slot;
        last_sequence_ = stored.sequence;
        J2T_LOGI(TAG, "configuration loaded from flash (record %lu)%s", static_cast<unsigned long>(stored.sequence),
                 stored.pinned ? " (channel mapping pinned)" : "");
    } else {
        J2T_LOGI(TAG, "using factory defaults (nothing valid stored)");
    }
}

rc::Config ConfigStore::get() const {
    Lock lock(cs_);
    return config_;
}

rc::kv::Result ConfigStore::setKey(const char* key, const char* value, char* err, std::size_t err_len) {
    Lock lock(cs_);
    return rc::kv::set(config_, key, value, err, err_len);
}

void ConfigStore::setMapping(const rc::MappingConfig& mapping, bool pinned) {
    Lock lock(cs_);
    config_.mapping = mapping;
    mapping_pinned_ = pinned;
}

bool ConfigStore::mappingPinned() const {
    Lock lock(cs_);
    return mapping_pinned_;
}

void ConfigStore::setMappingPinned(bool pinned) {
    Lock lock(cs_);
    mapping_pinned_ = pinned;
}

rc::ProfileSelection ConfigStore::selectDeviceMapping(uint16_t vid, uint16_t pid) {
    Lock lock(cs_);
    rc::ProfileSelection sel = rc::selectMapping(config_.mapping, vid, pid, mapping_pinned_);
    if (sel.apply) {
        config_.mapping = sel.mapping;
    }
    return sel;
}

void ConfigStore::copyMapping(rc::MappingConfig& mapping, bool& log_input) const {
    Lock lock(cs_);
    mapping = config_.mapping;
    log_input = config_.log_input;
}

void ConfigStore::copyFailsafe(rc::FailsafeMode& mode, uint32_t& timeout_ms, rc::MappingConfig& mapping) const {
    Lock lock(cs_);
    mode = config_.failsafe;
    timeout_ms = config_.input_timeout_ms;
    mapping = config_.mapping;
}

void ConfigStore::copySbus(rc::SbusConfig& sbus) const {
    Lock lock(cs_);
    sbus = config_.sbus;
}

void ConfigStore::copyCppm(rc::CppmConfig& cppm) const {
    Lock lock(cs_);
    cppm = config_.cppm;
}

bool ConfigStore::loadedFromFlash() const {
    Lock lock(cs_);
    return loaded_from_flash_;
}

bool ConfigStore::save() {
    rc::Config cfg;
    bool pinned = false;
    {
        Lock lock(cs_);
        cfg = config_;
        pinned = mapping_pinned_;
    }
    cfg.version = rc::kConfigVersion;
    const uint32_t magic = kMagic;
    const uint32_t sequence = last_slot_ >= 0 ? last_sequence_ + 1 : 1;
    const uint32_t size = sizeof(rc::Config);
    const uint32_t flags = pinned ? kFlagPinned : 0;

    // Build the record in the page buffer field by field (zeroed padding, erased tail).
    uint8_t* buf = g_program_buffer;
    std::memset(buf, 0xFF, kProgramSize);
    std::memset(buf, 0, sizeof(Record));
    std::memcpy(buf + offsetof(Record, magic), &magic, sizeof(magic));
    std::memcpy(buf + offsetof(Record, sequence), &sequence, sizeof(sequence));
    std::memcpy(buf + offsetof(Record, size), &size, sizeof(size));
    std::memcpy(buf + offsetof(Record, flags), &flags, sizeof(flags));
    std::memcpy(buf + offsetof(Record, config), &cfg, sizeof(cfg));
    const uint32_t crc = crc32(buf, offsetof(Record, crc));
    std::memcpy(buf + offsetof(Record, crc), &crc, sizeof(crc));

    // The slot that does not hold the current record. The whole firmware runs from RAM
    // (copy_to_ram), so neither core nor any interrupt handler touches the flash while it is
    // busy: no need to stop core 1 (the USB host) or to disable interrupts.
    const int slot = last_slot_ == 0 ? 1 : 0;
    flash_range_erase(slotOffset(slot), FLASH_SECTOR_SIZE);
    flash_range_program(slotOffset(slot), buf, kProgramSize);

    if (std::memcmp(slotRecord(slot), buf, sizeof(Record)) != 0) {
        J2T_LOGE(TAG, "flash verify failed in slot %d", slot);
        return false;
    }
    last_slot_ = slot;
    last_sequence_ = sequence;
    Lock lock(cs_);
    loaded_from_flash_ = true;
    return true;
}

bool ConfigStore::load() {
    Stored stored;
    if (!readLatest(stored)) {
        return false;
    }
    last_slot_ = stored.slot;
    last_sequence_ = stored.sequence;
    Lock lock(cs_);
    config_ = stored.config;
    config_.version = rc::kConfigVersion;
    mapping_pinned_ = stored.pinned;
    return true;
}

void ConfigStore::resetToDefaults() {
    {
        Lock lock(cs_);
        config_ = rc::defaultConfig();
        mapping_pinned_ = false;
        loaded_from_flash_ = false;
    }
    for (int slot = 0; slot < static_cast<int>(kSlotCount); ++slot) {
        flash_range_erase(slotOffset(slot), FLASH_SECTOR_SIZE);
    }
    last_slot_ = -1;
    last_sequence_ = 0;
}

}  // namespace app
