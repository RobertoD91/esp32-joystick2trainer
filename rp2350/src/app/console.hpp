// SPDX-License-Identifier: MIT
// Serial console on the USB-C port (CDC) for configuration and diagnostics. Same commands as
// the ESP32 firmware, plus 'bootsel'. Runs on core 0.
#pragma once

namespace app {

class ConfigStore;
class InputHub;
class UsbJoystick;
class SbusOutput;
class CppmOutput;
class FfbController;

struct ConsoleContext {
    ConfigStore* config;
    InputHub* hub;
    UsbJoystick* usb;
    SbusOutput* sbus;
    CppmOutput* cppm;
    FfbController* ffb;
};

/// `ctx` must outlive the program.
void startConsole(ConsoleContext* ctx);
/// Core 0 main loop: read the CDC port, run complete command lines.
void pollConsole();

/// A GPIO the outputs (SBUS, CPPM, LED) may use: 0..29 except the USB-A pins 12 and 13.
bool outputGpioUsable(int gpio);

}  // namespace app
