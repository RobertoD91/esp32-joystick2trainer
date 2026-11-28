// SPDX-License-Identifier: MIT
#include "platform.hpp"

#include <cstring>

#include "hardware/sync.h"
#include "pico/stdio.h"
#include "pico/stdio/driver.h"
#include "tusb.h"

namespace platform {

namespace {

// Console output ring. Large enough for the longest command output ('show', 'hid') and the
// boot log, which is kept until a terminal is opened.
constexpr std::size_t kRingSize = 16 * 1024;
char g_ring[kRingSize];
std::size_t g_head = 0;  // next write position
std::size_t g_count = 0;
uint32_t g_dropped = 0;
critical_section_t g_ring_cs;

void (*g_idle_hook)() = nullptr;

void ringWrite(const char* buf, int len) {
    if (len <= 0) {
        return;
    }
    Lock lock(g_ring_cs);
    for (int i = 0; i < len; ++i) {
        g_ring[g_head] = buf[i];
        g_head = (g_head + 1) % kRingSize;
        if (g_count < kRingSize) {
            ++g_count;
        } else {
            ++g_dropped;  // overwrote the oldest byte
        }
    }
}

std::size_t ringRead(char* out, std::size_t max) {
    Lock lock(g_ring_cs);
    const std::size_t n = g_count < max ? g_count : max;
    std::size_t tail = (g_head + kRingSize - g_count) % kRingSize;
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = g_ring[tail];
        tail = (tail + 1) % kRingSize;
    }
    g_count -= n;
    return n;
}

void stdioOutChars(const char* buf, int len) {
    ringWrite(buf, len);
}

stdio_driver_t g_driver = {
    .out_chars = &stdioOutChars,
    .out_flush = nullptr,
    .in_chars = nullptr,  // the console reads the CDC port directly
    .set_chars_available_callback = nullptr,
    .next = nullptr,
#if PICO_STDIO_ENABLE_CRLF_SUPPORT
    .last_ended_with_cr = false,
    .crlf_enabled = true,
#endif
};

}  // namespace

void initLock(critical_section_t& cs) {
    const int num = spin_lock_claim_unused(false);
    if (num >= 0) {
        critical_section_init_with_lock_num(&cs, static_cast<uint>(num));
    } else {
        critical_section_init(&cs);
    }
}

void initStdio() {
    initLock(g_ring_cs);
    stdio_set_driver_enabled(&g_driver, true);
}

void flushConsoleOutput() {
    if (!tud_cdc_connected()) {
        return;
    }
    char chunk[64];
    for (;;) {
        const uint32_t space = tud_cdc_write_available();
        if (space == 0) {
            break;
        }
        const std::size_t n = ringRead(chunk, space < sizeof(chunk) ? space : sizeof(chunk));
        if (n == 0) {
            break;
        }
        tud_cdc_write(chunk, static_cast<uint32_t>(n));
    }
    tud_cdc_write_flush();
}

uint32_t droppedConsoleBytes() {
    Lock lock(g_ring_cs);
    return g_dropped;
}

void setIdleHook(void (*hook)()) {
    g_idle_hook = hook;
}

void idleMs(uint32_t ms) {
    const absolute_time_t until = make_timeout_time_ms(ms);
    while (!time_reached(until)) {
        if (g_idle_hook != nullptr) {
            g_idle_hook();
        }
    }
}

}  // namespace platform
