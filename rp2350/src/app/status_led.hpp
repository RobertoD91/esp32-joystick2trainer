// SPDX-License-Identifier: MIT
// Status LED (RP2350): a WS2812 RGB LED, by default the one on the board (GPIO16).
//   green, steady         joystick connected, input valid
//   blue, slow blink      joystick connected, no valid input yet (or input timeout)
//   red, fast blink       no joystick
#pragma once

#include <cstdint>

#include "hardware/pio.h"

namespace app {

class ConfigStore;
class InputHub;

class StatusLed {
public:
    StatusLed(ConfigStore& config, InputHub& hub);
    /// Core 0. Returns false when disabled (led.gpio = -1) or on error.
    bool start(PIO pio, uint program_offset);
    /// Core 0 main loop.
    void poll();

private:
    void show(uint32_t grb);

    ConfigStore& config_;
    InputHub& hub_;
    PIO pio_ = nullptr;
    uint sm_ = 0;
    bool running_ = false;
    uint32_t shown_ = 0xFFFFFFFFu;
    int64_t next_update_us_ = 0;
};

}  // namespace app
