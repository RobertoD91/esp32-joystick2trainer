// SPDX-License-Identifier: MIT
// joystick2trainer for the Waveshare RP2350-USB-A: USB HID joystick -> SBUS + CPPM trainer
// bridge. The joystick goes into the USB-A port; the USB-C port powers the board and carries
// the configuration console.
//
// Data flow:
//   core 1: USB host (PIO USB) -> hid_core decoder -> InputHub (mapping)
//                              +-> FfbController (PID force feedback: centring spring)
//   core 0: InputHub -> SbusOutput (PIO + DMA, timer interrupt)
//                    -> CppmOutput (PIO + DMA, DMA interrupt)
//           USB device (CDC console), status LED
#include <atomic>

#include "app/config_store.hpp"
#include "app/console.hpp"
#include "app/cppm_output.hpp"
#include "app/ffb.hpp"
#include "app/input_hub.hpp"
#include "app/sbus_output.hpp"
#include "app/status_led.hpp"
#include "app/supervisor.hpp"
#include "app/usb_joystick.hpp"
#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "j2t.pio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "platform.hpp"
#include "tusb.h"

namespace {

const char* TAG = "main";

// The outputs' PIO block: Pico-PIO-USB takes PIO0 for the USB host.
PIO const kOutputPio = pio2;

app::UsbJoystick* g_usb = nullptr;
app::FfbController* g_ffb = nullptr;
app::StatusLed* g_led = nullptr;
std::atomic<bool> g_core1_ready{false};

// Core 1 runs the USB host, whose code paths (descriptor parsing, force feedback) need more
// than the default 2 KB of stack. 8-byte aligned as the ARM calling convention requires for
// the stack pointer (variadic doubles in printf are read wrong otherwise).
alignas(8) uint32_t g_core1_stack[16 * 1024 / sizeof(uint32_t)];

void core1Main() {
    g_usb->start();  // the PIO USB SOF interrupt is installed on this core
    g_core1_ready = true;
    for (;;) {
        platform::core1Heartbeat();
        g_usb->poll();
        g_ffb->poll();
    }
}

void serviceCore0() {
    platform::core0Heartbeat();
    tud_task();
    platform::flushConsoleOutput();
    if (g_led != nullptr) {
        g_led->poll();
    }
}

/// Validate the output pins of the stored configuration; a bad one disables that output.
void checkOutputPins(app::ConfigStore& config) {
    rc::Config cfg = config.get();
    char err[64];
    const auto disable = [&](const char* key, const char* what, int gpio) {
        J2T_LOGE(TAG, "%s on GPIO%d is not possible (USB-A pins, out of range or already used): disabled", what, gpio);
        config.setKey(key, "-1", err, sizeof(err));
    };
    if (cfg.sbus.gpio >= 0 && !app::outputGpioUsable(cfg.sbus.gpio)) {
        disable("sbus.gpio", "SBUS", cfg.sbus.gpio);
    }
    if (cfg.cppm.gpio >= 0 &&
        (!app::outputGpioUsable(cfg.cppm.gpio) || (cfg.sbus.enabled && cfg.cppm.gpio == cfg.sbus.gpio))) {
        disable("cppm.gpio", "CPPM", cfg.cppm.gpio);
    }
    cfg = config.get();
    if (cfg.led_gpio >= 0 &&
        (!app::outputGpioUsable(cfg.led_gpio) || (cfg.sbus.enabled && cfg.led_gpio == cfg.sbus.gpio) ||
         (cfg.cppm.enabled && cfg.led_gpio == cfg.cppm.gpio))) {
        disable("led.gpio", "the status LED", cfg.led_gpio);
    }
}

}  // namespace

int main() {
    // Pico-PIO-USB needs a system clock that is a multiple of 12 MHz.
    set_sys_clock_khz(120000, true);
    platform::initStdio();

    // Objects live for the whole program; allocated once and never destroyed.
    static app::ConfigStore config;
    static app::InputHub hub(config);
    static app::SbusOutput sbus(config, hub);
    static app::CppmOutput cppm(config, hub);
    static app::UsbJoystick usb(hub, config);
    static app::FfbController ffb(config);
    static app::StatusLed led(config, hub);
    static app::ConsoleContext console_ctx{&config, &hub, &usb, &sbus, &cppm, &ffb};

    J2T_LOGI(TAG, "joystick2trainer %s starting (Waveshare RP2350-USB-A, %lu MHz)", J2T_VERSION,
             static_cast<unsigned long>(clock_get_hz(clk_sys) / 1000000));
    app::supervisor::reportPreviousReset();
    config.init();
    checkOutputPins(config);

    // Console port (native USB, USB-C).
    const tusb_rhport_init_t device_init = {TUSB_ROLE_DEVICE, TUSB_SPEED_AUTO};
    tusb_init(BOARD_TUD_RHPORT, &device_init);

    // USB host on core 1. Wait until it is up: Pico-PIO-USB claims DMA channel 0 and PIO0,
    // which must happen before the outputs claim theirs.
    g_usb = &usb;
    g_ffb = &ffb;
    usb.attachFfb(&ffb);
    multicore_launch_core1_with_stack(&core1Main, g_core1_stack, sizeof(g_core1_stack));
    while (!g_core1_ready) {
        tud_task();
    }
    // From here on a stuck core 1 (frozen joystick input) reboots the board.
    app::supervisor::start();

    // Outputs: they emit nothing (failsafe "stop") or the failsafe values until a joystick is
    // connected, so the radio sees a well defined state from the start.
    if (pio_can_add_program(kOutputPio, &sbus_tx_program) && pio_can_add_program(kOutputPio, &cppm_program)) {
        const uint sbus_offset = pio_add_program(kOutputPio, &sbus_tx_program);
        const uint cppm_offset = pio_add_program(kOutputPio, &cppm_program);
        sbus.start(kOutputPio, sbus_offset);
        cppm.start(kOutputPio, cppm_offset);
    } else {
        J2T_LOGE(TAG, "no room for the output programs on PIO2");
    }
    if (pio_can_add_program(kOutputPio, &ws2812_program)) {
        if (led.start(kOutputPio, pio_add_program(kOutputPio, &ws2812_program))) {
            g_led = &led;
        }
    }

    app::startConsole(&console_ctx);
    platform::setIdleHook(&serviceCore0);
    J2T_LOGI(TAG, "ready; console on the USB-C port, type 'help'");

    for (;;) {
        serviceCore0();
        app::pollConsole();
    }
}
