// SPDX-License-Identifier: MIT
// CPPM (PPM sum) output (RP2350): the frame waveform from rc::cppm::encode is played by a PIO
// state machine as (level, duration) segments fed by DMA. The DMA completion interrupt queues
// the next frame while the current one is still being played (its last segment is the
// synchronisation gap), so frames follow each other without gaps or software jitter.
#pragma once

#include <atomic>
#include <cstdint>

#include "hardware/pio.h"
#include "pico/time.h"
#include "rc/config.hpp"
#include "rc/cppm.hpp"

namespace app {

class ConfigStore;
class InputHub;

class CppmOutput {
public:
    CppmOutput(ConfigStore& config, InputHub& hub);
    /// Core 0. Claims a state machine on `pio`, a DMA channel and DMA_IRQ_1. Returns false
    /// when disabled or on error.
    bool start(PIO pio, uint program_offset);
    bool running() const { return running_; }
    uint32_t framesSent() const { return frames_sent_; }

private:
    static void dmaIrqHandler();
    static int64_t retryAlarm(alarm_id_t id, void* user_data);
    /// Queue the next frame, or arm a retry alarm when nothing is to be sent (failsafe
    /// "stop"). Interrupt context (DMA completion or alarm), or start().
    void queueNextFrame();

    static CppmOutput* instance_;

    ConfigStore& config_;
    InputHub& hub_;
    PIO pio_ = nullptr;
    uint sm_ = 0;
    int dma_ = -1;
    bool running_ = false;
    uint32_t cycles_per_us_ = 0;
    // The DMA source: one word per segment (see cppm in j2t.pio). Only rewritten after the
    // DMA has moved all of it into the PIO FIFO.
    uint32_t words_[rc::cppm::kMaxSegments] = {0};
    std::atomic<uint32_t> frames_sent_{0};
};

}  // namespace app
