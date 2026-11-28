# Configuration reference

All settings live in one structure (`rc::Config`, `lib/rc_core/include/rc/config.hpp`) that is
persisted as a blob in NVS (namespace `j2t`, key `cfg`), plus one flag stored next to it in its
own key `map_pin` (u8): whether the channel mapping was chosen explicitly with
`profile apply <name>` (see [Built-in mappings](#built-in-mappings-device-profiles)). `save`
writes both, `defaults` erases both. The serial console exposes the configuration as
key/value pairs. Compile-time defaults for the GPIOs and timings are `-D` flags in
`platformio.ini` (`[j2t] build_flags`).

Changes made with `set` are in RAM only until `save`. Keys marked *reboot* are only read at
start-up; everything else takes effect immediately.

## Console commands

| Command | Description |
|---------|-------------|
| `help` | list commands |
| `status` | joystick (VID:PID, product), report statistics, outputs, current channels |
| `hid` | dump the parsed report descriptor fields and the axis/hat/button bindings |
| `profile` | the live channel mapping (a built-in one or `custom`, and whether it is pinned) and the connected device's profile |
| `profile list` | the built-in mappings with their VID:PID; `*` marks those identical to the live mapping |
| `profile apply` | load the connected device's own mapping and select automatically again (unpins) |
| `profile apply <name>` | load a built-in mapping by name (`generic` or a name from `profile list`) and **pin** it: connecting a device no longer replaces it |
| `profile auto` | unpin: from now on a built-in mapping follows the connected device (applied at once if one is connected) |
| `monitor [seconds]` | print live input state and channels five times per second |
| `show [prefix]` | print all keys or those starting with `prefix` (`show ch1.`, `show sbus`) |
| `get <key>` | print one key |
| `set <key> <value>` | change one key |
| `save` | write the configuration to NVS |
| `load` | discard unsaved changes and reload from NVS (then the connected device's profile is selected again) |
| `defaults` | factory defaults in RAM and erase the stored configuration (unpins; then the connected device's profile is selected again) |
| `ffb` | force feedback status (PID device, transport, actuator power, spring, last error) |
| `ffb test [ms]` | play a sine vibration for `ms` milliseconds (default 600) |
| `ffb apply` | re-send the spring/gain settings to the device |
| `reboot` | restart |

Booleans accept `1/0`, `on/off`, `true/false`, `yes/no`.

## Output keys

| Key | Range | Default | Description |
|-----|-------|---------|-------------|
| `sbus.enabled` | bool | 1 | enable the SBUS output (*reboot*) |
| `sbus.gpio` | -1..48 | 17 | SBUS TX pin, -1 disables (*reboot*) |
| `sbus.period` | 3000..50000 µs | 14000 | frame period; 7000 for "high speed" receivers |
| `sbus.inverted` | bool | 1 | 1 = standard SBUS (idle low, for the module bay S.PORT pin); 0 = UART polarity (idle high, for the AUX serial ports) |
| `sbus.flags` | bool | 0 | set the frame-lost/failsafe bits while in failsafe. EdgeTX ignores flagged frames, keep 0 for a radio; set 1 for flight controllers |
| `cppm.enabled` | bool | 1 | enable the CPPM output (*reboot*) |
| `cppm.gpio` | -1..48 | 18 | CPPM pin (*reboot*) |
| `cppm.channels` | 1..16 | 8 | channels per frame |
| `cppm.frame` | 5000..60000 µs | 22500 | nominal frame period |
| `cppm.pulse` | 100..600 µs | 300 | marker pulse width |
| `cppm.inverted` | bool | 0 | 0 = idle high, low pulses (standard); 1 = idle low, high pulses |
| `cppm.min` / `cppm.max` | 800..2200 µs | 900 / 2100 | channel clamp before encoding |
| `cppm.sync_min` | 2000..30000 µs | 4000 | minimum sync gap; the frame is stretched if needed |
| `cppm.sync_max` | 3000..40000 µs | 18000 | maximum sync gap; the frame is shortened if needed (EdgeTX rejects gaps above 19 ms) |

The CPPM frame is: for each channel a marker pulse followed by a space so that the pulse-start
to pulse-start distance equals the channel value, then a sync slot (marker + gap) that fills the
frame up to `cppm.frame`. With 8 channels at 1500 µs the sync gap is 10.5 ms.

## Failsafe and input keys

| Key | Values | Default | Description |
|-----|--------|---------|-------------|
| `failsafe.mode` | `stop`, `hold`, `preset` | `stop` | behaviour while no valid joystick input exists (before the first report, after unplug, after a data timeout). `stop`: no frames at all (EdgeTX falls back to its own sticks after 1 s). `hold`: repeat the last frame. `preset`: emit every channel's `chN.failsafe` value |
| `input.timeout` | 0..60000 ms | 0 | treat the input as lost when no report arrived for this long; 0 disables. Keep 0 unless the device is known to report continuously (most joysticks only report on change) |
| `led.gpio` | -1..48 | -1 | status LED: off = disabled, fast blink = no joystick, slow blink = joystick without valid data, solid = valid input (*reboot*) |
| `log.input` | bool | 0 | log every decoded report (debug only, floods the console) |

USB disconnection is always detected by the host stack independently of `input.timeout`.

## Force feedback keys

Only for joysticks that implement USB HID PID (Physical Interface Device) force feedback, such
as the SideWinder Force Feedback 2. Changes apply immediately; `save` persists them.

| Key | Range | Default | Description |
|-----|-------|---------|-------------|
| `ffb.enabled` | bool | 1 | master switch. 0 stops the centring spring and sets the device gain to 0 |
| `ffb.spring` | 0..100 % | 60 | strength of the centring spring (condition effect coefficients). 0 leaves the stick loose |
| `ffb.gain` | 0..100 % | 100 | PID device gain applied to every effect |
| `ffb.deadband` | 0..50 % | 0 | zone around the centre without spring force |
| `ffb.direction` | bool | 0 | how the spring's Set Effect report is encoded. 0 = per-axis form of the PID specification (Axes Enable X and Y, one condition block per axis). 1 = the form the Linux `hid-pidff` driver sends (Direction Enable set, direction north, axes bits clear). Try 1 if a device centres only one axis |

The spring is re-created on every connection; `ffb` on the console shows whether the device
accepted it, the device's effect memory (PID pool) and what the PID state report says (actuator
power, safety switch, effect playing). Output reports use the interrupt OUT endpoint when the
device has one; after a failed transfer the firmware retries over the control pipe
(`SET_REPORT`) and stays there for the rest of the connection (`ffb` shows which one is in use).

## Channel keys (`ch1` … `ch16`)

| Key | Values | Default | Description |
|-----|--------|---------|-------------|
| `chN.src` | `none`, `const`, `axis:<name>`, `btn:<1-32>`, `hatx`, `haty` | see table below | signal source. `none` and `const` output `chN.failsafe` |
| `chN.invert` | bool | 0 | reverse the direction (buttons: pressed = low) |
| `chN.toggle` | bool | 0 | buttons only: each press toggles the output instead of following the button |
| `chN.deadband` | 0..50 % | 2 (axes) | dead band around the centre, in percent of half travel; the remaining travel is rescaled so the end points stay reachable |
| `chN.expo` | 0..100 | 0 | exponential: 0 linear, 100 = cubic |
| `chN.min` / `chN.max` | 800..2200 µs | 1000 / 2000 | output end points (centre = their average) |
| `chN.trim` | -500..500 µs | 0 | offset added after scaling, clamped to min/max |
| `chN.failsafe` | 800..2200 µs | 1500 (1000 for buttons and throttle) | value in `preset` failsafe, and for `none`/`const` sources |

Axis names: `x`, `y`, `z`, `rx`, `ry`, `rz`, `slider`, `dial`, `wheel`, `throttle`, `rudder`,
`accelerator`, `brake`. They correspond to the HID usages Generic Desktop X…Wheel and Simulation
Controls Throttle/Rudder/Accelerator/Brake. If a device declares two `slider` usages the second
one is reachable as `dial`. Use `hid` to see which axes the connected joystick provides.

Processing order for an axis: HID value → normalised to -1…+1 (the device's logical range,
signed ranges keep 0 as the exact centre) → dead band → expo → invert → scaled to
`min`…`max` → + `trim` → clamped.

Hat switch: `hatx` is -1/0/+1 for left/centre/right, `haty` for down/centre/up, both mapped like
an axis (1000/1500/2000 µs by default).

### Built-in mappings (device profiles)

The channel mapping (`chN.*`) depends on the joystick. A few known devices have a built-in
**profile**, recognised by their USB VID:PID; every other device uses the **generic** mapping,
which is also the factory default.

When a joystick is connected (and after `defaults`, `load` and `profile auto`):

- if the live mapping is one of the built-in ones (generic or any profile) and is not the
  device's own, it is replaced by the device's mapping (its profile, or the generic one for a
  device without a profile). The change is in RAM; `save` keeps it.
- if the live mapping was changed with `set chN.…` (it matches no built-in mapping), it is
  **kept**, whatever the device. The console log and `status` say so, and `profile apply`
  loads the device's mapping on request.
- if the live mapping was chosen by name with `profile apply <name>`, it is **pinned** and
  kept as well, whatever the device, until `profile auto`, `profile apply` (no name) or
  `defaults`. Use this to give a stick without a profile one of the built-in mappings (for
  example `profile apply saitek-x52` for a similar HOTAS). `save` stores the pin with the rest
  of the configuration.

So with factory settings you can swap between the sticks below without touching the console,
and a tuned or explicitly chosen mapping is never lost to a reconnection. The rest of the configuration
(SBUS/CPPM, failsafe, force feedback) is not part of a profile.

| Profile | VID:PID | Device |
|---------|---------|--------|
| `generic` | any other | factory default |
| `sidewinder-ffb2` | 045E:001B | Microsoft SideWinder Force Feedback 2 (identical to `generic`) |
| `saitek-x52` | 06A3:075C | Saitek X52 Flight Control System, also the Logitech-branded X52 with the same PID |

#### `generic` and `sidewinder-ffb2`

| Channel | `src` | `invert` | Other |
|---------|-------|----------|-------|
| 1 | `axis:x` | 0 | deadband 2 |
| 2 | `axis:y` | 1 | deadband 2 |
| 3 | `axis:slider` | 1 | deadband 2, failsafe 1000 |
| 4 | `axis:rz` | 0 | deadband 2 |
| 5 | `btn:1` | 0 | failsafe 1000 |
| 6 | `btn:2` | 0 | failsafe 1000 |
| 7 | `hatx` | 0 | |
| 8 | `haty` | 0 | |
| 9…14 | `btn:3` … `btn:8` | 0 | failsafe 1000 |
| 15, 16 | `none` | | 1500 |

The Y and slider inversions match the SideWinder FFB2 (HID Y grows when pulling back, the
throttle lever reports 0 when pushed forward). Check them with `monitor` for other sticks.

#### `saitek-x52`

| Channel | `src` | `invert` | Other | X52 control |
|---------|-------|----------|-------|-------------|
| 1 | `axis:x` | 0 | deadband 2 | stick roll (ailerons) |
| 2 | `axis:y` | 1 | deadband 2 | stick pitch (elevator) |
| 3 | `axis:z` | 1 | deadband 0, failsafe 1000 | throttle lever |
| 4 | `axis:rz` | 0 | deadband 5 | stick twist (rudder) |
| 5 | `btn:1` | 0 | failsafe 1000 | trigger, first stage |
| 6 | `btn:2` | 0 | failsafe 1000 | FIRE |
| 7, 8 | `hatx`, `haty` | 0 | | stick 8-way POV hat |
| 9…14 | `btn:3` … `btn:8` | 0 | failsafe 1000 | A, B, C, pinkie, D, E |
| 15, 16 | `none` | | 1500 | |

The X52's input report has X/Y (11 bit), the twist Rz (10 bit), the throttle lever Z and the
throttle's two rotaries Rx/Ry and thumb slider (8 bit), 34 buttons, one hat and the throttle's
mouse mini-stick. The firmware binds all seven axes and the first 32 buttons (33 and 34 are the
mouse wheel); the mini-stick is on the HID Game Controls page and is not used. Free controls for
`set chN.src`: `axis:rx`, `axis:ry`, `axis:slider` and buttons 9…32. Button names from
[libx52](https://github.com/nirenjan/libx52): 9…14 the three toggle switches (first up, first
down, second up, …), 15 trigger second stage,
16…19 the stick's second hat (as buttons), 20…23 the throttle hat, 24…26 the mode selector (one
is always pressed), 27 Function, 28 Start/Stop, 29 Reset, 30 clutch (i), 31/32 mouse buttons.

Directions come from two independent sources that agree with each other and with the HID usage
tables: FlightGear's X52 joystick file (`Input/Joysticks/Saitek/X52.xml`, measured with
`js_demo`: roll and twist grow to the right, pitch and throttle grow when pulled back) and the
[Saitek-X52-PPM](https://github.com/xythobuz/Saitek-X52-PPM) project (X52 to RC PPM), which
inverts pitch and throttle. Neither was measured on a 075C specifically (FlightGear names no
PID, Saitek-X52-PPM supports 0255 and 0762), hence the bench check below. The twist gets a wider dead band
because it is the noisy axis of the X52 (that project uses about 5 % of half travel), the
throttle lever none because it has no centre. Not yet bench-tested with this firmware: check the directions with `monitor` (it prints
every axis; the `log.input` line only shows x, y, rz and slider) before the first flight.

PC tools number the X52's axes differently: Linux `jstest`, Chrome's Gamepad API and DirectInput
sort them by usage (0 X, 1 Y, 2 Z throttle, 3 Rx, 4 Ry, 5 Rz twist, 6 slider); libx52 and the
macOS browsers (Safari, Firefox) use the descriptor order (0 X, 1 Y, 2 Rz twist, 3 Z throttle,
4 and 5 the rotaries, 6 slider). The firmware does not use numbers: `axis:<name>` always means the HID usage.

## SBUS value mapping

Channel values in microseconds are converted with the FrSky/EdgeTX convention:
`sbus = (us - 880) * 8 / 5`, i.e. 988 µs → 172, 1500 µs → 992, 2012 µs → 1811. EdgeTX decodes
`(sbus - 992) * 5 / 8` back to ±512 for full travel, so 1000/1500/2000 µs give -500/0/+500.
