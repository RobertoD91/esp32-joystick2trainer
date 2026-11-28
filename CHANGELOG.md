# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions follow semantic versioning.

## [Unreleased]

### Added

- Built-in device profiles keyed on USB VID:PID (`lib/rc_core/src/profiles.cpp`): a known
  joystick gets its own channel mapping when it is connected, everything else the generic
  (factory) mapping. A mapping customised with `set chN.*`, or chosen by name with
  `profile apply <name>` (which pins it, stored in its own NVS key), is never replaced; the
  change is in RAM until `save`. New console command `profile` (`profile list`,
  `profile apply [name]`, `profile auto`); `status` shows the live mapping and the device's
  profile; `defaults` and `load` select the connected device's profile again. No change to the
  stored configuration blob layout.
- Saitek X52 Flight Control System (06A3:075C) profile `saitek-x52`: ailerons stick X,
  elevator stick Y (inverted), throttle lever Z (inverted, no dead band), rudder stick twist Rz
  (5 % dead band), buttons and hat as in the generic mapping. Directions from FlightGear's X52
  file and the Saitek-X52-PPM project; not yet bench-tested.
- The X52's report descriptor (119 bytes, published identically in Launchpad bug 492056 and
  libx52 issue #21) is a test fixture, with an end-to-end test from raw report to channels.

- `hardware/`: JR bay module prototype board (KiCad 7 project generated from `hardware/scripts/design.py`, Gerbers, pick-and-place, BOM, DRC report, OpenSCAD case in a standard and a lite variant) and the `esp32s3-module` PlatformIO environment (status LED on GPIO38). Not yet built or tested.
- Force feedback for USB HID PID joysticks: the firmware creates and runs the centring
  spring (configurable strength, gain and dead band through `ffb.*`), decodes the PID state
  report and offers a vibration test (`ffb test`). Generic, descriptor driven; verified
  against the SideWinder Force Feedback 2 descriptor in the unit tests, bench test pending.
- HID report descriptor parser now extracts OUTPUT and FEATURE fields, array usage lists,
  enclosing collections and HID units; new bit-field writer.
- Vendored copy of Espressif's `usb_host_hid` driver (`components/usb_host_hid`) with an
  interrupt OUT endpoint API for output reports (see its `NOTICE.md`).
- README: first-flight record, force feedback documentation, device support assessment.
- `ffb.direction` selects how the spring's Set Effect report is encoded: per-axis form of the
  PID specification (default) or the form the Linux driver sends.
- The PID pool feature report (effect memory, device/host managed) is read on connection and
  shown by `ffb`.
- `docs/device-support.md`: what "universal joystick support" would take.
- `docs/hardware-options.md`: other microcontrollers (ESP32-S2/P4/C3/C5, RP2040/RP2350) and
  an I2C status display, evaluated.

### Changed

- Configuration blob version 5 (adds `FfbConfig`, then `ffb.direction`). Version-3 blobs
  saved by 0.9.0 and version-4 blobs are migrated automatically; user settings are preserved.
- Spring effects are uploaded in the per-axis form (Axes Enable X and Y, Direction Enable
  clear) instead of a mix of both forms; vibrations use the direction form.

### Fixed

- Console `set` changes a single key under the configuration lock instead of writing back a
  whole copy of the configuration, so it can no longer undo a change made at the same moment
  by another task (such as the profile selection when a joystick is connected).
- Vendored HID driver: an output report that timed out or was rejected (STALL) left the OUT
  endpoint unusable until re-plug; the endpoint is now recovered and the OUT endpoint is
  quiesced when the interface is stopped or closed. The submit path runs under the driver's
  open/close mutex, closing a use-after-free window against a concurrent disconnect, and the
  install failure path no longer leaks two semaphores.
- Force feedback falls back to control-pipe `SET_REPORT` when the OUT endpoint fails.

## [0.9.0] - 2026-09-20

First hardware-validated release.

### Added

- ESP32-S3 native USB host with the Espressif `usb_host_hid` class driver, hot plug/unplug.
- Generic HID report descriptor parser and joystick decoder (report IDs, signed axes, hat
  switch, variable and array buttons), verified against the SideWinder Force Feedback 2
  descriptor in the unit tests.
- SBUS output on UART1 with hardware inversion (standard or UART polarity, configurable period).
- CPPM output on the RMT peripheral (channels, pulse width, frame length, polarity and sync gap
  limits configurable; frames kept inside EdgeTX's 4-19 ms sync window).
- Configurable per-channel mapping: source, inversion, dead band, expo, end points, trim,
  failsafe value, button toggle.
- Failsafe modes `stop`, `hold`, `preset` on USB disconnect or optional data timeout.
- Serial console (`show`, `set`, `save`, `status`, `hid`, `monitor`, …) with NVS persistence.
- Host-side unit tests (43 cases) and GitHub Actions CI: format check, tests, firmware build,
  GitHub Pages web flasher (ESP Web Tools) and release assets.
- Documentation: wiring and EdgeTX setup for the RadioMaster TX16S MKII, configuration
  reference, evaluation of existing projects.

### Verified

- SideWinder Force Feedback 2 + ESP32-S3-DevKitC-1 + TX16S MKII, SBUS on the AUX serial port
  (`Master/Serial`, `sbus.inverted 0`), with an ExpressLRS module in the external bay.

### Not yet verified

- CPPM on the trainer jack (`Master/Jack`) and SBUS on the module bay S.PORT pin.

[Unreleased]: https://github.com/RobertoD91/esp32-joystick2trainer/compare/v0.9.0...HEAD
[0.9.0]: https://github.com/RobertoD91/esp32-joystick2trainer/releases/tag/v0.9.0
