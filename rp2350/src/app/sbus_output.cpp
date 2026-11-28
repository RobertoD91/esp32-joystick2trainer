// SPDX-License-Identifier: MIT
#include "app/sbus_output.hpp"

#include "app/config_store.hpp"
#include "app/input_hub.hpp"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "j2t.pio.h"
#include "platform.hpp"

namespace app {

namespace {
const char* TAG = "sbus";
constexpr uint32_t kBaud = 100000;
constexpr uint32_t kCyclesPerBit = 8;  // sbus_tx: one OUT with 7 delay cycles

/// One 8E2 character as 12 line bits, LSB first: start, data, even parity, two stops.
uint32_t lineCharacter(uint8_t byte) {
    const uint32_t parity = static_cast<uint32_t>(__builtin_parity(byte));
    return (static_cast<uint32_t>(byte) << 1) | (parity << 9) | (1u << 10) | (1u << 11);
}
}  // namespace

SbusOutput::SbusOutput(ConfigStore& config, InputHub& hub) : config_(config), hub_(hub) {}

bool SbusOutput::start(PIO pio, uint program_offset) {
    config_.copySbus(cfg_);
    if (!cfg_.enabled || cfg_.gpio < 0) {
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
    const uint pin = static_cast<uint>(cfg_.gpio);
    const float div = static_cast<float>(clock_get_hz(clk_sys)) / static_cast<float>(kBaud * kCyclesPerBit);
    sbus_tx_program_init(pio_, sm_, program_offset, pin, div);
    applyPolarity(cfg_.inverted);

    dma_channel_config c = dma_channel_get_default_config(static_cast<uint>(dma_));
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, pio_get_dreq(pio_, sm_, true));
    dma_channel_configure(static_cast<uint>(dma_), &c, &pio_->txf[sm_], words_, rc::sbus::kFrameSize, false);

    active_period_us_ = cfg_.period_us;
    running_ = true;
    // Negative delay: the period is measured between the starts of the callbacks.
    if (!add_repeating_timer_us(-static_cast<int64_t>(active_period_us_), &SbusOutput::timerEntry, this, &timer_)) {
        J2T_LOGE(TAG, "no free timer");
        running_ = false;
        return false;
    }
    J2T_LOGI(TAG, "started on GPIO%d, %s, period %lu us", cfg_.gpio,
             cfg_.inverted ? "inverted (standard SBUS)" : "non-inverted", static_cast<unsigned long>(cfg_.period_us));
    return true;
}

void SbusOutput::applyPolarity(bool inverted) {
    active_inverted_ = inverted;
    gpio_set_outover(static_cast<uint>(cfg_.gpio), inverted ? GPIO_OVERRIDE_INVERT : GPIO_OVERRIDE_NORMAL);
}

bool SbusOutput::timerEntry(repeating_timer_t* t) {
    static_cast<SbusOutput*>(t->user_data)->tick(t);
    return true;
}

void SbusOutput::tick(repeating_timer_t* t) {
    // Timer interrupt on core 0: no logging here.
    rc::SbusConfig cfg;
    config_.copySbus(cfg);
    if (cfg.period_us != active_period_us_) {
        active_period_us_ = cfg.period_us;
        t->delay_us = -static_cast<int64_t>(active_period_us_);  // from the next tick on
    }
    if (dma_channel_is_busy(static_cast<uint>(dma_))) {
        return;  // the previous frame is still going out (cannot happen at >= 7 ms periods)
    }
    if (cfg.inverted != active_inverted_) {
        applyPolarity(cfg.inverted);
    }
    const OutputDecision d = hub_.decide();
    if (!d.emit) {
        return;
    }
    rc::sbus::Flags flags;
    if (d.failsafe && cfg.failsafe_flags) {
        flags.frame_lost = true;
        flags.failsafe = true;
    }
    rc::sbus::Buffer buffer;
    rc::sbus::encodeFrame(d.frame, flags, buffer);
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        words_[i] = lineCharacter(buffer[i]);
    }
    dma_channel_transfer_from_buffer_now(static_cast<uint>(dma_), words_, rc::sbus::kFrameSize);
    ++frames_sent_;
}

}  // namespace app
