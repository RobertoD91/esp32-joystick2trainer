// SPDX-License-Identifier: MIT
#include "app/supervisor.hpp"

#include <cstdint>

#include "hardware/structs/watchdog.h"
#include "hardware/watchdog.h"
#include "pico/time.h"
#include "platform.hpp"
#include "usb_port.h"

namespace app::supervisor {

namespace {

const char* TAG = "supervisor";

constexpr int64_t kCheckPeriodUs = 5000;
constexpr int64_t kMaxFrameGapUs = 10000;   // SOF every 1 ms
constexpr int64_t kStartGraceUs = 100000;   // first frames after start()
constexpr int64_t kMaxTaskGapUs = 3000000;  // core 1 task context
// Core 0 main loop. Its longest legitimate block is 'defaults' erasing two flash sectors (up to
// 400 ms each on the W25Q16) plus the verify.
constexpr int64_t kMaxMainLoopGapUs = 2000000;
constexpr uint32_t kHardwareWatchdogMs = 100;

// Kept in a watchdog scratch register (0-3 survive the reboot and are not used by the SDK or
// the bootrom) to tell the next run what happened.
constexpr uint32_t kMagicMask = 0xFFFFFF00u;
constexpr uint32_t kMagic = 0x4A325300u;  // "J2S"
constexpr uint32_t kReasonFrames = 1;
constexpr uint32_t kReasonTask = 2;
constexpr uint32_t kReasonMainLoop = 3;

repeating_timer_t g_timer;
bool g_running = false;
uint32_t g_last_frame = 0;
uint32_t g_last_beat = 0;
uint32_t g_last_main = 0;
int64_t g_frame_change_us = 0;
int64_t g_beat_change_us = 0;
int64_t g_main_change_us = 0;

bool tick(repeating_timer_t*) {
    // Timer interrupt on core 0: no logging, no locks.
    const int64_t now = platform::nowUs();
    const uint32_t frame = j2t_usb_frame_number();
    const uint32_t beat = platform::core1HeartbeatValue();
    const uint32_t main_beat = platform::core0HeartbeatValue();
    if (frame != g_last_frame) {
        g_last_frame = frame;
        g_frame_change_us = now;
    }
    if (beat != g_last_beat) {
        g_last_beat = beat;
        g_beat_change_us = now;
    }
    if (main_beat != g_last_main) {
        g_last_main = main_beat;
        g_main_change_us = now;
    }
    uint32_t reason = 0;
    if (now - g_frame_change_us > kMaxFrameGapUs) {
        reason = kReasonFrames;
    } else if (now - g_beat_change_us > kMaxTaskGapUs) {
        reason = kReasonTask;
    } else if (now - g_main_change_us > kMaxMainLoopGapUs) {
        reason = kReasonMainLoop;
    }
    if (reason == 0) {
        watchdog_update();
        return true;
    }
    // Core 1 stuck means frozen joystick input; a stuck core 0 main loop means a dead console
    // (and its bootloader commands) and a stale status LED. Reboot now: the outputs come back in
    // failsafe and stay there until the joystick is enumerated again.
    watchdog_hw->scratch[0] = kMagic | reason;
    watchdog_reboot(0, 0, 0);
    return false;
}

}  // namespace

void reportPreviousReset() {
    const uint32_t mark = watchdog_hw->scratch[0];
    watchdog_hw->scratch[0] = 0;
    if (!watchdog_caused_reboot()) {
        return;
    }
    if ((mark & kMagicMask) == kMagic) {
        const uint32_t reason = mark & 0xFFu;
        J2T_LOGE(TAG, "the previous run was ended by the supervisor: %s",
                 reason == kReasonFrames ? "the USB host (core 1) stopped running its 1 ms frames"
                 : reason == kReasonTask ? "the USB host (core 1) stopped making progress"
                                         : "the console/LED loop (core 0) stopped making progress");
    } else if (watchdog_enable_caused_reboot()) {
        J2T_LOGE(TAG, "the previous run was ended by the hardware watchdog (core 0 interrupts stopped)");
    }
}

void start() {
    const int64_t now = platform::nowUs();
    g_last_frame = j2t_usb_frame_number();
    g_last_beat = platform::core1HeartbeatValue();
    g_last_main = platform::core0HeartbeatValue();
    g_frame_change_us = now + kStartGraceUs;
    g_beat_change_us = now;
    g_main_change_us = now;
    if (!add_repeating_timer_us(-kCheckPeriodUs, &tick, nullptr, &g_timer)) {
        J2T_LOGE(TAG, "no free timer: core 1 is not supervised");
        return;
    }
    g_running = true;
    watchdog_enable(kHardwareWatchdogMs, true);
    J2T_LOGI(TAG, "watching the USB host (core 1), the console loop (core 0) and the hardware watchdog (%lu ms)",
             static_cast<unsigned long>(kHardwareWatchdogMs));
}

void stop() {
    if (g_running) {
        cancel_repeating_timer(&g_timer);
        g_running = false;
    }
    watchdog_disable();
}

}  // namespace app::supervisor
