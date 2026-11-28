// SPDX-License-Identifier: MIT
#include "app/cppm_output.hpp"

#include "app/config_store.hpp"
#include "app/input_hub.hpp"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "j2t.pio.h"
#include "platform.hpp"

namespace app {

namespace {
const char* TAG = "cppm";
constexpr uint32_t kCyclesPerUs = 10;     // state machine at 10 MHz: 0.1 us resolution
constexpr uint32_t kSegmentOverhead = 3;  // two OUTs and the last JMP of each segment
constexpr int64_t kRetryUs = 10000;       // poll for input while nothing is sent
constexpr uint kDmaIrqIndex = 1;          // DMA_IRQ_1 (Pico-PIO-USB uses no DMA interrupt)
}  // namespace

CppmOutput* CppmOutput::instance_ = nullptr;

CppmOutput::CppmOutput(ConfigStore& config, InputHub& hub) : config_(config), hub_(hub) {}

bool CppmOutput::start(PIO pio, uint program_offset) {
    rc::CppmConfig cfg;
    config_.copyCppm(cfg);
    if (!cfg.enabled || cfg.gpio < 0) {
        J2T_LOGI(TAG, "disabled");
        return false;
    }
    const int sm = pio_claim_unused_sm(pio, false);
    dma_ = dma_claim_unused_channel(false);
    if (sm < 0 || dma_ < 0) {
        J2T_LOGE(TAG, "no free PIO state machine or DMA channel");
        if (sm >= 0) {
            pio_sm_unclaim(pio, static_cast<uint>(sm));
        }
        if (dma_ >= 0) {
            dma_channel_unclaim(static_cast<uint>(dma_));
            dma_ = -1;
        }
        return false;
    }
    pio_ = pio;
    sm_ = static_cast<uint>(sm);
    cycles_per_us_ = kCyclesPerUs;
    const rc::cppm::Config wave = rc::cppm::sanitize(cfg.wave);
    const bool idle_level = !wave.inverted;
    const float div = static_cast<float>(clock_get_hz(clk_sys)) / static_cast<float>(kCyclesPerUs * 1000000u);
    cppm_program_init(pio_, sm_, program_offset, static_cast<uint>(cfg.gpio), div, idle_level);

    dma_channel_config c = dma_channel_get_default_config(static_cast<uint>(dma_));
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, pio_get_dreq(pio_, sm_, true));
    dma_channel_configure(static_cast<uint>(dma_), &c, &pio_->txf[sm_], words_, 0, false);

    instance_ = this;
    dma_irqn_set_channel_enabled(kDmaIrqIndex, static_cast<uint>(dma_), true);
    irq_add_shared_handler(dma_get_irq_num(kDmaIrqIndex), &CppmOutput::dmaIrqHandler,
                           PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
    irq_set_enabled(dma_get_irq_num(kDmaIrqIndex), true);
    running_ = true;

    J2T_LOGI(TAG, "started on GPIO%d: %u channels, %lu us frame, %u us pulses, idle %s", cfg.gpio, wave.channels,
             static_cast<unsigned long>(wave.frame_us), wave.pulse_us, idle_level ? "high" : "low");

    // The interrupts above take over from here.
    const uint32_t irq_state = save_and_disable_interrupts();
    queueNextFrame();
    restore_interrupts(irq_state);
    return true;
}

void CppmOutput::dmaIrqHandler() {
    CppmOutput* self = instance_;
    if (self == nullptr || !dma_irqn_get_channel_status(kDmaIrqIndex, static_cast<uint>(self->dma_))) {
        return;  // shared handler: another channel's interrupt
    }
    dma_irqn_acknowledge_channel(kDmaIrqIndex, static_cast<uint>(self->dma_));
    self->queueNextFrame();
}

int64_t CppmOutput::retryAlarm(alarm_id_t, void* user_data) {
    static_cast<CppmOutput*>(user_data)->queueNextFrame();
    return 0;  // queueNextFrame() arms a new alarm itself if needed
}

void CppmOutput::queueNextFrame() {
    // Interrupt context: no logging. Configuration changes (channels, timings, polarity)
    // apply from the next frame on.
    rc::CppmConfig cfg;
    config_.copyCppm(cfg);
    const rc::cppm::Config wave = rc::cppm::sanitize(cfg.wave);
    const OutputDecision d = hub_.decide();
    if (!d.emit) {
        // Failsafe "stop": the line rests at the idle level of the last frame. Check again
        // shortly.
        if (add_alarm_in_us(kRetryUs, &CppmOutput::retryAlarm, this, true) < 0) {
            running_ = false;  // no alarm slot left: give up rather than spin
        }
        return;
    }
    const rc::cppm::Waveform wf = rc::cppm::encode(d.frame, wave);
    uint32_t count = 0;
    for (std::size_t i = 0; i < wf.count && count < rc::cppm::kMaxSegments; ++i) {
        uint32_t cycles = wf.segments[i].us * cycles_per_us_;
        if (cycles < kSegmentOverhead + 1) {
            cycles = kSegmentOverhead + 1;
        }
        words_[count++] = (wf.segments[i].level ? 1u : 0u) | ((cycles - kSegmentOverhead) << 1);
    }
    if (count == 0) {
        add_alarm_in_us(kRetryUs, &CppmOutput::retryAlarm, this, true);
        return;
    }
    dma_channel_transfer_from_buffer_now(static_cast<uint>(dma_), words_, count);
    ++frames_sent_;
}

}  // namespace app
