# Pico-PIO-USB (vendored)

Source: https://github.com/sekigon-gonnoc/Pico-PIO-USB, tag **0.7.3**
(commit `b186e36bea0f3bcc2ee94ca1fa81e7f71281443a`), `src/` and `LICENSE` only. MIT License,
copyright (c) 2021 sekigon-gonnoc (see `LICENSE`).

Why this revision: it is the one TinyUSB master pins. The Pico SDK 2.2.0's TinyUSB 0.18 pins
0.6.1, but 0.6.1 completes a transfer with an error on the first bad transaction (TinyUSB
0.18's hub driver then stops polling the hub for good), opens a new endpoint 0 entry on every
enumeration attempt, sends full-speed SOFs instead of keep-alives to low-speed devices, has
no RP2350-E9 workaround and can wait forever for the end of a packet inside the 1 ms
start-of-frame interrupt. The functions, structures and interrupt bits TinyUSB 0.18's
`hcd_pio_usb.c` uses are unchanged in 0.7.3; the firmware builds against it without warnings.

## Local change

One change, in `src/pio_usb.c`, `pio_usb_bus_receive_packet_and_handshake()`, marked
`J2T_RX_BOUND` (the build checks for the marker):

```diff
       uint8_t data = pio_sm_get(pio_usb_rx, sm_rx) >> 24;
-      if (idx < rx_buf_len) {
-        usb_rx_buffer[idx] = data;
+      if (idx >= rx_buf_len) {
+        return -1;
       }
+      usb_rx_buffer[idx] = data;
```

A line held in the J state (D+ high: the Waveshare RP2350-USB-A's R13 pull-up with nothing
plugged in, or a device unplugged in the middle of a packet) never produces an end of packet,
and the PIO NRZI decoder keeps delivering bytes, each of which restarts the loop's 7 µs
timeout. Without the bound the loop never ends: core 1 stays inside the SOF interrupt (USB
host dead, outputs frozen on their last values) and after about 32 KB the `int16_t` index
wraps and the loop writes below the buffer. With it, such a packet fails like any other bad
transaction after 128 bytes (about 0.1 ms at full speed). Valid packets are at most 68 bytes.

When updating to a newer Pico-PIO-USB, check whether the loop is still unbounded and carry
the change (and the marker) over.
