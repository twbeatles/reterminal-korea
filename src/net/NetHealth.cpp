#include "NetHealth.h"

namespace kdash {
namespace net {

NetHealthAction NetHealth::EndPass(uint32_t now_ms, const NetHealthStats& s) {
  const bool dead =
      s.hosts_attempted >= 2 && s.http_responses == 0 && s.tls_failures == 0;
  if (!dead) {
    // A single-host outage, a TLS chain break, or any HTTP response (even a
    // server error) proves the uplink works: not a dead-link pass.
    dead_passes_ = 0;
    return NetHealthAction::None;
  }
  ++dead_passes_;
  // Doc threshold: 3 consecutive dead passes and >=15min since pass 1 is
  // approximated by the caller cadence (USB 30s); require 3 passes here and
  // gate the radio reset on the escalation clock.
  if (dead_passes_ < 3) return NetHealthAction::None;
  if (escalations_ > 0 &&
      (uint32_t)(now_ms - last_escalation_ms_) < escalation_gap_ms_)
    return NetHealthAction::None;
  ++escalations_;
  last_escalation_ms_ = now_ms;
  escalation_gap_ms_ = 60u * 60u * 1000u;  // after the first reset: hourly max
  return NetHealthAction::RadioReset;
}

}  // namespace net
}  // namespace kdash
