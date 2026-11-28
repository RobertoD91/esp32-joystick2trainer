// SPDX-License-Identifier: MIT
#include "app/status_led.hpp"

#include "app/config_store.hpp"
#include "app/input_hub.hpp"
#include "hardware/clocks.h"
#include "j2t.pio.h"
#include "platform.hpp"

namespace app {

namespace {
const char* TAG = "led";
constexpr uint32_t kBitRate = 800000;
constexpr uint32_t kCyclesPerBit = 10;
constexpr uint8_t kLevel = 24;  // of 255: bright enough indoors, not dazzling

constexpr uint32_t grb(uint8_t r, uint8_t g, uint8_t b) {
    return (static_cast<uint32_t>(g) << 16) | (static_cast<uint32_t>(r) << 8) | b;
}
constexpr uint32_t kOff = grb(0, 0, 0);
constexpr uint32_t kGreen = grb(0, kLevel, 0);
constexpr uint32_t kBlue = grb(0, 0, kLevel);
constexpr uint32_t kRed = grb(kLevel, 0, 0);
}  // namespace

StatusLed::StatusLed(ConfigStore& config, InputHub& hub) : config_(config), hub_(hub) {}

bool StatusLed::start(PIO pio, uint program_offset) {
    const int gpio = config_.get().led_gpio;
    if (gpio < 0) {
        return false;
    }
    const int sm = pio_claim_unused_sm(pio, false);
    if (sm < 0) {
        J2T_LOGW(TAG, "no free PIO state machine");
        return false;
    }
    pio_ = pio;
    sm_ = static_cast<uint>(sm);
    const float div = static_cast<float>(clock_get_hz(clk_sys)) / static_cast<float>(kBitRate * kCyclesPerBit);
    ws2812_program_init(pio_, sm_, program_offset, static_cast<uint>(gpio), div);
    running_ = true;
    J2T_LOGI(TAG, "status LED (WS2812) on GPIO%d", gpio);
    return true;
}

void StatusLed::show(uint32_t value) {
    if (value == shown_ || pio_sm_is_tx_fifo_full(pio_, sm_)) {
        return;
    }
    pio_sm_put(pio_, sm_, value << 8u);  // 24 bits, left aligned
    shown_ = value;
}

void StatusLed::poll() {
    if (!running_) {
        return;
    }
    const int64_t now = platform::nowUs();
    if (now < next_update_us_) {
        return;
    }
    next_update_us_ = now + 20000;  // 50 Hz is plenty for a status light
    const uint32_t ms = static_cast<uint32_t>(now / 1000);
    if (hub_.inputValid()) {
        show(kGreen);
    } else if (hub_.connected()) {
        show((ms / 500) % 2 == 0 ? kBlue : kOff);
    } else {
        show((ms / 150) % 2 == 0 ? kRed : kOff);
    }
}

}  // namespace app
