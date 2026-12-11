#pragma once
// OPS-04: "link up, no internet" detector (portable).
// Wi-Fi link can be up while DHCP/NAT/DNS on the path is broken; every HTTPS
// attempt then fails without an HTTP response. This state machine counts
// passes with attempts on >=2 hosts but zero HTTP responses (TLS-only
// failures excluded: a chain break is OPS-01, not a dead uplink) and
// escalates a radio reset with 30min -> 60min spacing.
#include <stdint.h>

namespace kdash {
namespace net {

struct NetHealthStats {
  int hosts_attempted = 0;  // distinct hosts with >=1 HTTPS attempt this pass
  int http_responses = 0;   // attempts that got any HTTP response (any status)
  int tls_failures = 0;     // attempts that failed in TLS handshake
};

enum class NetHealthAction : uint8_t { None = 0, RadioReset };

class NetHealth {
 public:
  // Feed one completed fetch pass. Returns RadioReset when the radio should
  // be re-associated now. Battery mode never calls this (fresh connect
  // each wake).
  NetHealthAction EndPass(uint32_t now_ms, const NetHealthStats& s);

  int dead_passes() const { return dead_passes_; }
  int escalations() const { return escalations_; }

 private:
  int dead_passes_ = 0;
  int escalations_ = 0;
  uint32_t last_escalation_ms_ = 0;
  uint32_t escalation_gap_ms_ = 30u * 60u * 1000u;
};

}  // namespace net
}  // namespace kdash
