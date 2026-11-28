// SPDX-License-Identifier: MIT
// Supervisor (core 0): reboots the board when core 1, the USB host, stops. The outputs run on
// core 0 and would otherwise keep repeating the last joystick values for ever; after the
// reboot they start in failsafe until the joystick is enumerated again.
//
// Two signals are watched from a 5 ms timer interrupt on core 0:
//  - the PIO USB start-of-frame counter, advanced by core 1's 1 ms SOF interrupt: if it stops
//    for 10 ms, core 1 is stuck with interrupts off or inside that interrupt;
//  - a heartbeat bumped by core 1's main loop and its blocking waits: if it stops for 3 s,
//    core 1 is stuck in task context (TinyUSB's longest legitimate block, the enumeration
//    debounce, is about half a second).
// The same interrupt feeds the hardware watchdog (100 ms), which covers core 0 itself.
#pragma once

namespace app::supervisor {

/// Log why the previous run ended when the supervisor or the hardware watchdog ended it.
/// Call early in main(), after the console output is set up.
void reportPreviousReset();
/// Core 0, once core 1 has started the USB host: start the checks and the hardware watchdog.
void start();
/// Stop the checks and the hardware watchdog (before rebooting into the USB bootloader).
void stop();

}  // namespace app::supervisor
