#pragma once
// OPS-08: LAN portal /status operations block (pure formatter, no secrets).
// The caller (PortalRunner, ESP-only) fills OpsSnapshot from device state;
// BuildOpsStatus renders it into bounded text. SSID, IP, keys and tokens
// must never enter this struct.
#include <stddef.h>
#include <stdint.h>

namespace kdash {
namespace portal {

struct OpsProvider {
  int64_t last_success_utc = 0;
  int fails = 0;
  bool auth_blocked = false;
  bool auth_expired = false;
  int tls_consec = 0;
};

struct OpsSnapshot {
  char fw[16] = {0};
  char reset[16] = {0};
  int64_t uptime_sec = 0;
  uint32_t boots = 0;
  uint32_t crashes = 0;
  char last_crash[64] = {0};
  bool safe_mode = false;
  int64_t safe_retry_sec = -1;
  int safe_probes = 0;
  uint32_t heap_free = 0;
  uint32_t heap_largest = 0;
  uint32_t psram_free = 0;
  int rssi_dbm = 0;
  int64_t wifi_up_sec = 0;
  uint32_t wifi_reconnects = 0;
  uint32_t no_internet = 0;
  bool time_verified = false;
  char time_source[8] = {0};  // "NTP"/"RTC"/"NONE"
  long ntp_stale_h = -1;
  OpsProvider providers[7] = {};
  uint32_t panel_full_today = 0;
  uint32_t panel_fast_today = 0;
  int64_t panel_last_full_age_h = -1;
  int nvs_writes_today = 0;
};

// Appends the ops block to [out, out+cap). Returns bytes used, or 0 when
// the block does not fit (caller keeps the base status without it).
size_t BuildOpsStatus(const OpsSnapshot& s, char* out, size_t cap);

}  // namespace portal
}  // namespace kdash
