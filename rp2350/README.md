# joystick2trainer on the Waveshare RP2350-USB-A

A port of the firmware to the [Waveshare RP2350-USB-A](https://www.waveshare.com/wiki/RP2350-USB-A),
a small RP2350A board with a **USB-A host port** on board: the joystick plugs straight into it, no
OTG or Y-cable needed. The USB-C port powers the board and carries the configuration console.

> **Status: experimental.** The firmware builds without warnings, CI builds it on every push and
> the code was reviewed, but it has **not been run on the board yet**. The ESP32-S3 firmware is
> the one that has flown. Bench-test the outputs before connecting a radio you care about.

Everything that is not hardware specific is shared with the ESP32-S3 firmware unchanged: the
HID report descriptor parser and joystick decoder, the PID force feedback client, the SBUS and
CPPM encoders, the channel mapping, the device profiles and the configuration keys (`lib/`).
Only the platform layer in `rp2350/src` is new; it mirrors `src/app` module by module.

```text
USB HID joystick ──USB-A──► PIO USB host (core 1, TinyUSB + Pico-PIO-USB, GPIO12/13)
                                 │  HID descriptor parser, decoder, mapping, force feedback
                                 ▼
                            InputHub ──► SBUS: PIO UART 100000 8E2, inverted, DMA ──► GPIO0
                                     └─► CPPM: PIO segment player, DMA           ──► GPIO1
PC / terminal ◄──USB-C──── CDC console (core 0)                status: RGB LED (GPIO16)
```

## Contents

- [The board and the R13 pull-up](#the-board-and-the-r13-pull-up)
- [Wiring](#wiring)
- [Power](#power)
- [Flashing](#flashing)
- [Console](#console)
- [Status LED](#status-led)
- [Building](#building)
- [Differences from the ESP32-S3 firmware](#differences-from-the-esp32-s3-firmware)
- [How it works](#how-it-works)
- [Known limitations](#known-limitations)

## The board and the R13 pull-up

From the [schematic](https://files.waveshare.com/wiki/RP2350-USB-A/RP2350-USB-A.pdf): the USB-A
port's D+ and D- go to GPIO12 and GPIO13 through 27 Ω resistors, its VBUS is the board's 5 V
rail (VSYS), and **R13, a 1.5 kΩ pull-up from D+ to 3.3 V, is fitted** so that the port can also
be used as a USB *device*. For a host port that resistor is wrong: the port always looks as if a
full-speed device were plugged in.

**Recommended: remove R13** (it sits next to the USB-A connector, labelled R13 in the
schematic). Waveshare's own FAQ says the same: it is needed for hot plugging and for low-speed
devices. With R13 removed, plugging and unplugging are detected immediately, like on the
ESP32-S3.

With R13 still fitted the firmware works around it, with limits:

| Situation | R13 removed | R13 fitted |
|-----------|-------------|------------|
| Full-speed joystick plugged in before power-up | works | works |
| Joystick plugged in later | found at once | found at the next enumeration retry (every 3 s) |
| Joystick unplugged | detected at once, outputs to failsafe | detected after about 12 unanswered polls (12-120 ms, depending on the joystick's polling interval), outputs to failsafe |
| Low-speed device (many cheap gamepads) | works | **does not work** (the pull-up hides the device's speed) |
| A device that is not a joystick unplugged | detected at once | detected within about 4 s (the firmware checks it with GET_STATUS every 2 s) |
| Joystick behind a hub, hub unplugged | detected at once | joystick: outputs to failsafe at once; port reset after 3 s |
| Hub unplugged while no joystick was in use | detected at once | detected after about 3 s (TinyUSB stops polling the hub; the firmware then resets the port), a joystick plugged in afterwards is found at the next retry |

Most flight sticks are full-speed devices (the SideWinder Force Feedback 2 and the Saitek X52
should be; `lsusb -t` on Linux or USB Device Tree Viewer on Windows shows 12M / "Full speed"),
cheap gamepads are often low-speed (1.5M). The firmware logs
`USB-A port occupied but no device answers: retrying the enumeration every 3 s` when it is
retrying; that line is normal with R13 fitted and nothing plugged in.

## Wiring

The castellated header (pin 1 is GPIO0):

| Header pin | Signal | Use |
|-----------:|--------|-----|
| **1** | **GPIO0** | **SBUS out** (default) |
| **2** | **GPIO1** | **CPPM out** (default) |
| 3-11 | GPIO2-GPIO10 | free |
| 12-15 | GPIO26-GPIO29 | free (ADC pins, **not** 5 V tolerant) |
| 16 | 3V3 | |
| **17** | **GND** | signal ground to the radio |
| 18 | VSYS | 5 V rail (= USB-C VBUS = USB-A VBUS) |

| Signal | GPIO | Level | Change with |
|--------|------|-------|-------------|
| SBUS out | 0 | 3.3 V, idle low (inverted, standard SBUS) | `set sbus.gpio N`, `set sbus.inverted 0/1` |
| CPPM out | 1 | 3.3 V, idle high, 300 µs low pulses | `set cppm.gpio N`, `set cppm.inverted 0/1` |
| Status LED | 16 | on-board WS2812 RGB LED | `set led.gpio N` (a WS2812 on another pin), `-1` off |
| USB host D+/D- | 12 / 13 | USB-A port | fixed |
| Console | USB-C | USB CDC serial port | fixed |

Any GPIO from 0 to 29 except 12 and 13 can carry SBUS, CPPM or the LED (the outputs are
generated by the PIO, so polarity and pin are free); pins changed with `set` take effect after
`save` and `reboot`. Prefer GPIO0-10: they are 5 V tolerant, so a radio input with a 5 V
pull-up does no harm, while GPIO26-29 are not.

The radio side is the same as for the ESP32-S3: see
[Wiring to the TX16S MKII](../README.md#wiring-to-the-tx16s-mkii) and
[EdgeTX setup](../README.md#edgetx-setup) in the main README (SBUS on the AUX serial port is the
path that has flown; CPPM on the trainer jack: tip = CPPM, sleeve = GND).

## Power

Power the board through **USB-C with 5 V**: a USB charger, a power bank, or a PC while
configuring. The joystick on the USB-A port is fed from the same 5 V rail, so the supply must
cover both (the SideWinder FFB2 declares 100 mA and has its own mains supply for the motors; the
X52 draws its LEDs and MFD from USB).

The **VSYS** header pin is the same rail as USB-C VBUS, with no diode in between: a 5 V BEC can
feed the board there, but then do **not** also connect the USB-C port to a PC (the two supplies
would be shorted together). Never connect VSYS to the radio's module bay `BATT` pin (battery
voltage, up to 8.4 V).

## Flashing

1. Hold the **BOOT** button and connect the USB-C cable (or, with the firmware already running,
   type `bootsel` in the console).
2. A drive called `RP2350` appears. Copy `j2t_rp2350.uf2` onto it.
3. The board reboots into the firmware; the LED blinks red until a joystick is connected.

With the board in the bootloader, `picotool load -x j2t_rp2350.uf2` works too. A "1200 baud
touch" (opening the console port at 1200 baud, as Arduino uploaders do) also reboots the running
firmware into the bootloader.

The UF2 comes from the CI artifacts (`esp32-joystick2trainer-rp2350-<commit>`), from a release,
or from a local build.

## Console

The USB-C port is a USB serial port (`2E8A:0009`, the Pico SDK's own; no driver needed). Open it
with any terminal, at any baud rate: `pio device monitor`, `screen /dev/ttyACM0`, PuTTY, the
Arduino serial monitor. The terminal must assert DTR (all of these do); output written before a
terminal was opened, including the boot log, is kept and shown when it opens.

The commands are those of the ESP32-S3 firmware (`help`, `status`, `show`, `get`, `set`, `save`,
`load`, `defaults`, `hid`, `profile`, `monitor`, `ffb`, `reboot`, see
[docs/configuration.md](../docs/configuration.md)) plus `bootsel`. `monitor` stops at any key.
The configuration keys and their meaning are identical; only the GPIO numbers differ.

## Status LED

| Colour | Meaning |
|--------|---------|
| green, steady | joystick connected, input valid: frames carry live values |
| blue, slow blink | joystick connected, no valid input yet (or `input.timeout` expired) |
| red, fast blink | no joystick: outputs in failsafe |

## Building

Requirements: CMake 3.13+, Ninja or Make, Python 3, git, the Arm GNU toolchain
(`arm-none-eabi-gcc` 13 or later; Ubuntu: `gcc-arm-none-eabi libnewlib-arm-none-eabi
libstdc++-arm-none-eabi-newlib`) and the **Pico SDK 2.2.0** with its TinyUSB submodule:

```bash
git clone --depth 1 --branch 2.2.0 https://github.com/raspberrypi/pico-sdk.git ~/pico-sdk
git -C ~/pico-sdk submodule update --init --depth 1 lib/tinyusb

cmake -S rp2350 -B rp2350/build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
cmake --build rp2350/build          # -> rp2350/build/j2t_rp2350.uf2
```

[Pico-PIO-USB](https://github.com/sekigon-gonnoc/Pico-PIO-USB) 0.7.3 is vendored in
`rp2350/third_party/Pico-PIO-USB` with one local safety fix (a bound on its packet receive
loop; why, and why 0.7.3 rather than the 0.6.1 TinyUSB 0.18 pins: its
[NOTICE.md](third_party/Pico-PIO-USB/NOTICE.md)). `-DPICO_PIO_USB_PATH=...` selects another
checkout, which the configure step rejects unless it carries the fix. The SDK builds
`picotool` from source unless one is installed.
The unit tests of the shared libraries run on the host as before: `pio test -e native` from the
repository root.

## Differences from the ESP32-S3 firmware

- **Configuration storage**: two 4 KB flash sectors just below the last one, used
  alternately, each record with a sequence number and a CRC-32. The last sector is left free
  because copying a UF2 file erases it on A2-stepping chips (erratum RP2350-E10), and boards
  with A2 chips exist. A save never erases the record it replaces, so a power
  cut during `save` keeps the previous configuration. The mapping pin flag
  (`profile apply <name>`) is part of the same record, so it is saved atomically with the
  mapping. The stored configuration is not shared with, or migrated from, an ESP32.
- **Console** on the USB-C port (CDC) instead of a UART; `bootsel` added.
- **Outputs** generated by PIO state machines fed by DMA, on any GPIO; SBUS frames start from a
  timer interrupt, CPPM frames are chained from the DMA completion interrupt (no gap between
  frames, 0.1 µs resolution).
- **USB host**: TinyUSB on PIO USB instead of the ESP-IDF host library. A USB hub between the
  board and the joystick is supported. HID report descriptors up to 4096 bytes.
- **Status LED**: RGB colours instead of blink patterns on a single LED.
- No web flasher (copying a UF2 file is just as easy).

## How it works

| Core | Work |
|------|------|
| 1 | TinyUSB host and Pico-PIO-USB (its 1 ms start-of-frame interrupt runs here), HID descriptor parsing and decoding, channel mapping, force feedback (its blocking transfers keep the USB host running while they wait) |
| 0 | USB device (CDC console), console commands, SBUS (timer interrupt), CPPM (DMA interrupt), status LED |

- The joystick state crosses from core 1 to the outputs through `InputHub`, protected by
  critical sections (hardware spin lock plus interrupts off, copies only).
- The firmware is built `copy_to_ram`: it runs entirely from SRAM, which gives the PIO USB host
  steady timing and lets `save` erase and program the flash without pausing core 1 or the
  output interrupts.
- The system clock is 120 MHz, a multiple of 12 MHz as Pico-PIO-USB requires. Pico-PIO-USB uses
  PIO0 and DMA channel 0; the outputs and the LED use PIO2 and other DMA channels.
- Disconnection is detected by the USB host (port events, or failed transfers when R13 is
  fitted), not by a data timeout, as on the ESP32-S3; `input.timeout` is available for devices
  that stream continuously.
- A **supervisor** on core 0 reboots the board if core 1 stops: its 1 ms USB frames stalled for
  10 ms, or no progress for 3 s (its main loop, its blocking waits and TinyUSB's own delays all
  count). Otherwise a stuck USB host would leave the outputs repeating the last joystick
  values; after the reboot they start in failsafe. It also reboots when core 0's own main loop
  (console, status LED) has not run for 2 s. The same 5 ms check feeds the hardware watchdog
  (100 ms), which covers core 0 with interrupts off, a stuck interrupt handler or a crash. The
  next boot logs which of these ended the previous run.
- **Stuck enumerations** are cleared by the firmware, R13 or not: with no joystick in use, a
  hub that TinyUSB no longer polls, or a device that was configured but never finished
  enumerating, gets the port reset (once, until things look healthy again, so a device that
  always fails the same way is not reset in a loop), and every port reset also ends an
  enumeration left pending behind a hub, which TinyUSB 0.18 would otherwise keep for ever.

## Known limitations

- Not yet run on the board (see the status note at the top).
- **Hubs** work, with two TinyUSB 0.18 limitations: while another device enumerates on the hub,
  the USB host is busy for about half a second and the joystick's input is held (outputs keep
  the last values); and TinyUSB has a single control pipe, so plugging a device into the hub
  at the very moment force feedback is being set up can make the hub stop reporting new
  devices. The joystick keeps working; once it is unplugged (or the hub is replugged) the
  firmware resets the port within a few seconds and everything is enumerated again. Plug the
  joystick straight into the board when you can.
- Two hubs in a row, or more than 4 devices behind the hub, are not supported (TinyUSB is
  built for one hub and 4 devices): the extra device cannot be enumerated, and TinyUSB then
  stops looking at the hub, which can keep the joystick from being found.
- With R13 fitted: no low-speed devices, slower plug detection, and the hub case in the table
  above. Removing R13 avoids all of it.
- A joystick whose own firmware freezes while its USB interface keeps answering "nothing new"
  (NAK) looks idle, not gone: the outputs hold its last values, as on the ESP32-S3. Only
  `input.timeout` covers that, and only for devices that report continuously.
- The configuration is stored separately from (and not migrated to or from) an ESP32 board.
