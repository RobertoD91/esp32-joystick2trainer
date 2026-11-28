// SPDX-License-Identifier: MIT
// SBUS output (RP2350): 100 kbaud 8E2 characters shifted out by a PIO state machine, fed by
// DMA, one frame per timer tick. Inverted (standard SBUS) through the GPIO output override, so
// no external inverter is needed. Works on any GPIO.
#pragma once

#include <atomic>
#include <cstdint>

#include "hardware/pio.h"
#include "pico/time.h"
#include "rc/config.hpp"
#include "rc/sbus.hpp"

namespace app {

class ConfigStore;
class InputHub;

class SbusOutput {
public:
    SbusOutput(ConfigStore& config, InputHub& hub);
    /// Core 0. Claims a state machine on `pio` and a DMA channel and starts the frame timer.
    /// Returns false when disabled or on error.
    bool start(PIO pio, uint program_offset);
    bool running() const { return running_; }
    uint32_t framesSent() const { return frames_sent_; }

private:
    static bool timerEntry(repeating_timer_t* t);
    void tick(repeating_timer_t* t);
    void applyPolarity(bool inverted);

    ConfigStore& config_;
    InputHub& hub_;
    rc::SbusConfig cfg_{};
    PIO pio_ = nullptr;
    uint sm_ = 0;
    int dma_ = -1;
    repeating_timer_t timer_{};
    bool running_ = false;
    uint32_t active_period_us_ = 0;
    bool active_inverted_ = true;
    // One 12-bit line character per word (see sbus_tx in j2t.pio).
    uint32_t words_[rc::sbus::kFrameSize] = {0};
    std::atomic<uint32_t> frames_sent_{0};
};

}  // namespace app
