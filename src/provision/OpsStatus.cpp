#include "OpsStatus.h"

#include <stdio.h>
#include <string.h>

namespace kdash {
namespace portal {
namespace {

void Uptime(int64_t sec, char* out, size_t cap) {
  if (sec < 0) sec = 0;
  snprintf(out, cap, "%ldd%02ldh", (long)(sec / 86400), (long)((sec / 3600) % 24));
}

}  // namespace

size_t BuildOpsStatus(const OpsSnapshot& s, char* out, size_t cap) {
  if (!out || cap < 64) return 0;
  char up[16] = {0}, wup[16] = {0};
  Uptime(s.uptime_sec, up, sizeof(up));
  Uptime(s.wifi_up_sec, wup, sizeof(wup));
  char fw[sizeof(s.fw)], reset[sizeof(s.reset)], src[sizeof(s.time_source)];
  snprintf(fw, sizeof(fw), "%s", s.fw);
  snprintf(reset, sizeof(reset), "%s", s.reset);
  snprintf(src, sizeof(src), "%s", s.time_source);
  int n = snprintf(out, cap,
                   "ops fw=%s up=%s reset=%s boots=%lu crashes=%lu\n"
                   "safe=%d retry=%lds probes=%d crash=%s\n"
                   "mem heap=%lu largest=%lu psram=%lu stack n/a nvs=%d/48\n"
                   "net rssi=%d up=%s re=%lu noinet=%lu\n"
                   "time %s verified=%d ntp_stale=%ldh\n"
                   "panel full=%lu fast=%lu last_full=%ldh\n",
                   fw, up, reset, (unsigned long)s.boots, (unsigned long)s.crashes,
                   (int)s.safe_mode, (long)s.safe_retry_sec, s.safe_probes,
                   s.last_crash[0] ? s.last_crash : "-",
                   (unsigned long)s.heap_free, (unsigned long)s.heap_largest,
                   (unsigned long)s.psram_free, s.nvs_writes_today,
                   s.rssi_dbm, wup, (unsigned long)s.wifi_reconnects,
                   (unsigned long)s.no_internet,
                   src, (int)s.time_verified, s.ntp_stale_h,
                   (unsigned long)s.panel_full_today, (unsigned long)s.panel_fast_today,
                   (long)s.panel_last_full_age_h);
  if (n <= 0 || (size_t)n >= cap) return 0;
  // Per-provider TLS/auth flags (worst first, bounded to the buffer).
  size_t used = (size_t)n;
  for (int i = 0; i < 7 && used + 48 < cap; i++) {
    const OpsProvider& p = s.providers[i];
    if (!p.auth_blocked && !p.auth_expired && p.tls_consec < 3 && p.fails == 0)
      continue;
    char line[64];
    snprintf(line, sizeof(line), "p%d fail=%d auth=%d exp=%d tls=%d\n", i, p.fails,
             (int)p.auth_blocked, (int)p.auth_expired, p.tls_consec);
    const size_t len = strlen(line);
    if (used + len + 1 > cap) break;
    memcpy(out + used, line, len + 1);
    used += len;
  }
  return used;
}

}  // namespace portal
}  // namespace kdash
