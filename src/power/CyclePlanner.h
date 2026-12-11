#pragma once
// CyclePlanner: wake -> plan (T05 3-1). Portable.
// Decides Wi-Fi/render/portal/sleep from wake reason, buttons, clock,
// battery and provider due state. Never loops; single pure function.
#include <stdint.h>

#include "../app/Coordinator.h"
#include "../ui/Layout.h"

namespace kdash {
namespace power {

enum class CycleWake : uint8_t { Timer = 0, Button, FirstBoot, Unknown };

struct CycleInput {
  CycleWake reason = CycleWake::Timer;
  uint8_t button_mask = 0;  // bit0=KEY0 ...
  bool long_press = false;
  int64_t now_utc = 0;
  bool clock_verified = false;
  bool usb = false;  // U-12 unresolved => false (battery schedule)
  int battery_mv = -1;
  const app::AppState* st = nullptr;
  int64_t next_due_utc = INT64_MAX;
  int crashes = 0;
  // OPS-02: safe-mode probation state (host-testable pure inputs).
  int64_t safe_elapsed_sec = 0;  // seconds since safe-mode entry
  int safe_probes = 0;           // completed probation attempts so far
  bool safe_recover_request = false;  // KEY0 short in safe mode: probe now
};

struct CyclePlan {
  bool connect_wifi = false;
  bool sync_clock = false;    // NTP recovery only; HTTPS still requires verified UTC
  bool force_refresh = false;
  bool enter_portal = false;
  ui::Page page = ui::Page::Life;
  bool render = false;
  int64_t sleep_seconds = 3600;
  bool low_battery_mode = false;
  bool safe_mode = false;
  bool probation = false;  // OPS-02: one trial cycle inside safe mode
  int64_t safe_next_retry_sec = 0;  // seconds until the next probation
};

// OPS-02: probation backoff 1h, 2h, 4h ... capped at 24h.
inline int64_t SafeProbeDelaySec(int probes) {
  int64_t d = (int64_t)3600 << (probes < 0 ? 0 : (probes > 10 ? 10 : probes));
  if (d < 3600) d = 3600;
  if (d > 86400) d = 86400;
  return d;
}

inline bool SafeProbeDue(int probes, int64_t elapsed_sec) {
  return elapsed_sec >= SafeProbeDelaySec(probes);
}

inline constexpr int64_t kMaxSleepBatterySec = 6 * 3600;
inline constexpr int64_t kMaxSleepLowSec = 24 * 3600;
inline constexpr int64_t kMinSleepSec = 60;

CyclePlan PlanCycle(const CycleInput& in);

}  // namespace power
}  // namespace kdash
