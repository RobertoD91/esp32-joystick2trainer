// SPDX-License-Identifier: MIT
// Small platform layer for the RP2350 port: cross-core locks, time, logging and the console
// output path (stdio -> RAM ring -> USB CDC, drained on core 0).
//
// Core split:
//   core 0: USB device (CDC console), console commands, SBUS/CPPM outputs (PIO + DMA, driven
//           by timer and DMA interrupts), status LED.
//   core 1: USB host on the PIO USB port (TinyUSB + Pico-PIO-USB, whose 1 ms SOF interrupt
//           runs on this core), joystick decoding and force feedback.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "pico/critical_section.h"
#include "pico/time.h"

namespace platform {

/// Scoped lock on a critical section: a hardware spin lock plus interrupts off on the calling
/// core, so it protects data shared between the two cores and with interrupt handlers. Keep
/// the protected code short (copies only).
class Lock {
public:
    explicit Lock(critical_section_t& cs) : cs_(cs) { critical_section_enter_blocking(&cs_); }
    ~Lock() { critical_section_exit(&cs_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    critical_section_t& cs_;
};

/// Initialise a critical section on one of the SDK's striped spin locks. They are shared
/// between users, which is fine because these critical sections are never nested (nesting two
/// that share a lock would deadlock); it leaves the few claimable spin locks (the SDK's own
/// critical_section_init takes one each, TinyUSB uses two) free.
void initLock(critical_section_t& cs);

/// Microseconds since boot (64-bit, never wraps in practice).
inline int64_t nowUs() {
    return static_cast<int64_t>(time_us_64());
}

/// Core 1 liveness counter read by the supervisor (app/supervisor.hpp). Core 1 bumps it from
/// its main loop and from every blocking wait; only core 1 writes it.
extern std::atomic<uint32_t> g_core1_heartbeat;
inline void core1Heartbeat() {
    g_core1_heartbeat.store(g_core1_heartbeat.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}
inline uint32_t core1HeartbeatValue() {
    return g_core1_heartbeat.load(std::memory_order_relaxed);
}

/// Core 0 main loop liveness counter, bumped by its background service (main.cpp), which also
/// runs inside every console wait (idleMs()); only core 0's task context writes it.
extern std::atomic<uint32_t> g_core0_heartbeat;
inline void core0Heartbeat() {
    g_core0_heartbeat.store(g_core0_heartbeat.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}
inline uint32_t core0HeartbeatValue() {
    return g_core0_heartbeat.load(std::memory_order_relaxed);
}

/// Install the stdio driver that feeds the console ring. Call once, first thing in main().
void initStdio();

/// Core 0: move buffered console output to the CDC port (only while a terminal is open, i.e.
/// DTR set; until then the newest output is kept, the oldest dropped).
void flushConsoleOutput();

/// Number of console output bytes dropped because the ring was full.
uint32_t droppedConsoleBytes();

/// Core 0 background work (USB device, console output, LED...), registered by main(). Called
/// from idleMs() so that long console commands keep everything else running.
void setIdleHook(void (*hook)());
/// Core 0: run the idle hook for `ms` milliseconds.
void idleMs(uint32_t ms);

}  // namespace platform

// ESP-IDF style log lines: "I (1234) tag: message". printf is safe from both cores (the
// stdio layer serialises it); never call these from an interrupt handler.
#define J2T_LOG(level, tag, fmt, ...) \
    std::printf("%c (%lu) %s: " fmt "\n", level, static_cast<unsigned long>(time_us_64() / 1000), tag, ##__VA_ARGS__)
#define J2T_LOGE(tag, fmt, ...) J2T_LOG('E', tag, fmt, ##__VA_ARGS__)
#define J2T_LOGW(tag, fmt, ...) J2T_LOG('W', tag, fmt, ##__VA_ARGS__)
#define J2T_LOGI(tag, fmt, ...) J2T_LOG('I', tag, fmt, ##__VA_ARGS__)
