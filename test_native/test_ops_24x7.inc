// OPS 24x7 regression tests (docs/22). Portable, host-only.
#include <string.h>

#include "../src/app/Coordinator.h"
#include "../src/net/CaBundle.h"
#include "../src/net/NetHealth.h"
#include "../src/net/WifiSupervisor.h"
#include "../src/power/CyclePlanner.h"
#include "../src/ui/RefreshPolicy.h"
#include "../src/util/CrashSummary.h"
#include "../src/util/DailyStats.h"
#include "../src/providers/ResultCodes.h"
#include "../src/provision/OpsStatus.h"
#include "../src/ui/ViewModel.h"

static kdash::app::AppState OpsState() {
  kdash::app::AppState st;
  st.settings = ConfiguredSettings();
  return st;
}

static kdash::power::CycleInput OpsInput(kdash::app::AppState* st) {
  kdash::power::CycleInput in;
  in.st = st;
  in.now_utc = 1700000000LL;
  in.clock_verified = true;
  in.usb = true;
  in.reason = kdash::power::CycleWake::Timer;
  in.next_due_utc = in.now_utc;
  return in;
}

void test_ops01_ca_bundle_selection(void) {
  TEST_ASSERT_NOT_NULL(kdash::net::kCaDataGoKr);
  TEST_ASSERT_NOT_NULL(kdash::net::kCaExim);
  TEST_ASSERT_NOT_NULL(kdash::net::kCaKis);
  TEST_ASSERT_NOT_NULL(kdash::net::kCaBundlePem);
  TEST_ASSERT_NOT_NULL(strstr(kdash::net::kCaDataGoKr, "BEGIN CERTIFICATE"));
  TEST_ASSERT_NOT_NULL(strstr(kdash::net::kCaExim, "BEGIN CERTIFICATE"));
  TEST_ASSERT_NOT_NULL(strstr(kdash::net::kCaKis, "BEGIN CERTIFICATE"));
  // Host selection.
  TEST_ASSERT_EQUAL_STRING(kdash::net::kCaDataGoKr,
      kdash::net::CaBundleForUrl("https://apis.data.go.kr/1360000/x"));
  TEST_ASSERT_EQUAL_STRING(kdash::net::kCaExim,
      kdash::net::CaBundleForUrl("https://oapi.koreaexim.go.kr/site/x"));
  TEST_ASSERT_EQUAL_STRING(kdash::net::kCaKis,
      kdash::net::CaBundleForUrl("https://openapi.koreainvestment.com:9443/oauth2/tokenP"));
  TEST_ASSERT_NULL(kdash::net::CaBundleForUrl("https://evil.example/x"));
  TEST_ASSERT_NULL(kdash::net::CaBundleForUrl(nullptr));
  // Each split bundle holds 3 roots (primary + 2 backups).
  auto count_roots = [](const char* pem) {
    int n = 0;
    for (const char* p = pem; (p = strstr(p, "BEGIN CERTIFICATE")) != nullptr; n++, p++);
    return n;
  };
  TEST_ASSERT_EQUAL(3, count_roots(kdash::net::kCaDataGoKr));
  TEST_ASSERT_EQUAL(3, count_roots(kdash::net::kCaExim));
  TEST_ASSERT_EQUAL(3, count_roots(kdash::net::kCaKis));
}

void test_ops01_tls_streak(void) {
  kdash::app::AppState st = OpsState();
  auto p = kdash::sched::Provider::KmaNow;
  TEST_ASSERT_FALSE(kdash::app::TlsNeedsFirmwareUpdate(st.providers[(int)p]));
  kdash::app::NoteTlsResult(st, p, true, false);
  kdash::app::NoteTlsResult(st, p, true, false);
  TEST_ASSERT_FALSE(kdash::app::TlsNeedsFirmwareUpdate(st.providers[(int)p]));
  kdash::app::NoteTlsResult(st, p, true, false);
  TEST_ASSERT_TRUE(kdash::app::TlsNeedsFirmwareUpdate(st.providers[(int)p]));
  // Any successful handshake clears the streak.
  kdash::app::NoteTlsResult(st, p, false, true);
  TEST_ASSERT_FALSE(kdash::app::TlsNeedsFirmwareUpdate(st.providers[(int)p]));
  // Other transport errors leave the streak untouched.
  kdash::app::NoteTlsResult(st, p, true, false);
  kdash::app::NoteTlsResult(st, p, false, false);
  TEST_ASSERT_EQUAL(1, st.providers[(int)p].tls_consec);
  // MarkResult Ok also clears.
  kdash::app::NoteTlsResult(st, p, true, false);
  kdash::app::NoteTlsResult(st, p, true, false);
  kdash::app::MarkResult(st, p, kdash::Outcome::Ok, 100, true, -1, 0);
  TEST_ASSERT_EQUAL(0, st.providers[(int)p].tls_consec);
}

void test_ops02_safe_backoff(void) {
  TEST_ASSERT_EQUAL_INT64(3600, kdash::power::SafeProbeDelaySec(0));
  TEST_ASSERT_EQUAL_INT64(7200, kdash::power::SafeProbeDelaySec(1));
  TEST_ASSERT_EQUAL_INT64(14400, kdash::power::SafeProbeDelaySec(2));
  TEST_ASSERT_EQUAL_INT64(86400, kdash::power::SafeProbeDelaySec(10));
  TEST_ASSERT_EQUAL_INT64(86400, kdash::power::SafeProbeDelaySec(100));
  TEST_ASSERT_TRUE(kdash::power::SafeProbeDue(0, 3600));
  TEST_ASSERT_FALSE(kdash::power::SafeProbeDue(0, 3599));
  TEST_ASSERT_TRUE(kdash::power::SafeProbeDue(1, 7200));
  TEST_ASSERT_FALSE(kdash::power::SafeProbeDue(2, 14000));
}

void test_ops02_safe_probation_plan(void) {
  kdash::app::AppState st = OpsState();
  // crashes=3, no time elapsed: stays in safe mode.
  auto in = OpsInput(&st);
  in.crashes = 3;
  in.safe_probes = 0;
  in.safe_elapsed_sec = 0;
  auto p0 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p0.safe_mode);
  TEST_ASSERT_FALSE(p0.probation);
  TEST_ASSERT_TRUE(p0.safe_next_retry_sec > 0);
  // After 1h: probation trial.
  in.safe_elapsed_sec = 3600;
  auto p1 = kdash::power::PlanCycle(in);
  TEST_ASSERT_FALSE(p1.safe_mode);
  TEST_ASSERT_TRUE(p1.probation);
  // KEY0 short requests immediate trial even before the wait.
  in.safe_elapsed_sec = 10;
  in.safe_recover_request = true;
  auto p2 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p2.probation);
  TEST_ASSERT_FALSE(p2.safe_mode);
  // Second probe waits 2h.
  in.safe_recover_request = false;
  in.safe_probes = 1;
  in.safe_elapsed_sec = 3600;
  auto p3 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p3.safe_mode);
  TEST_ASSERT_FALSE(p3.probation);
  in.safe_elapsed_sec = 7200;
  auto p4 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p4.probation);
  // Cap at 24h.
  in.safe_probes = 10;
  in.safe_elapsed_sec = 86399;
  auto p5 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p5.safe_mode);
  in.safe_elapsed_sec = 86400;
  auto p6 = kdash::power::PlanCycle(in);
  TEST_ASSERT_TRUE(p6.probation);
}

void test_ops04_net_health_escalation(void) {
  using kdash::net::NetHealth;
  using kdash::net::NetHealthAction;
  using kdash::net::NetHealthStats;
  NetHealth h;
  NetHealthStats dead;
  dead.hosts_attempted = 2;
  dead.http_responses = 0;
  dead.tls_failures = 0;
  // Two dead passes: no action yet.
  TEST_ASSERT_TRUE(h.EndPass(0, dead) == NetHealthAction::None);
  TEST_ASSERT_TRUE(h.EndPass(30000, dead) == NetHealthAction::None);
  TEST_ASSERT_EQUAL(2, h.dead_passes());
  // Third dead pass: escalate.
  TEST_ASSERT_TRUE(h.EndPass(60000, dead) == NetHealthAction::RadioReset);
  TEST_ASSERT_EQUAL(1, h.escalations());
  // Immediate repeat is gated (hourly after the first reset).
  TEST_ASSERT_TRUE(h.EndPass(90000, dead) == NetHealthAction::None);
  // Single-host outage never escalates.
  NetHealth h2;
  NetHealthStats single;
  single.hosts_attempted = 1;
  for (int i = 0; i < 5; i++)
    TEST_ASSERT_TRUE(h2.EndPass((uint32_t)(i * 30000), single) == NetHealthAction::None);
  TEST_ASSERT_EQUAL(0, h2.escalations());
  // TLS-only failures are a chain break (OPS-01), not a dead uplink.
  NetHealth h3;
  NetHealthStats tls;
  tls.hosts_attempted = 3;
  tls.tls_failures = 3;
  for (int i = 0; i < 5; i++)
    TEST_ASSERT_TRUE(h3.EndPass((uint32_t)(i * 30000), tls) == NetHealthAction::None);
  TEST_ASSERT_EQUAL(0, h3.escalations());
  // Any HTTP response (even a server error) clears the streak.
  NetHealthStats ok;
  ok.hosts_attempted = 2;
  ok.http_responses = 1;
  TEST_ASSERT_TRUE(h.EndPass(120000, ok) == NetHealthAction::None);
  TEST_ASSERT_EQUAL(0, h.dead_passes());
}

void test_ops03_crash_summary(void) {
  using kdash::crash::Summary;
  char line[kdash::crash::kLineCap];
  Summary s;
  // Invalid summary never carries secrets, only the fixed word.
  s.valid = false;
  kdash::crash::FormatLine(s, line, sizeof(line));
  TEST_ASSERT_EQUAL_STRING("crash: none", line);
  // Valid summary: fields present, secrets absent (no register dump).
  strncpy(s.task, "loopTask", sizeof(s.task) - 1);
  s.pc = 0x42001234u;
  s.cause = 6u;
  s.bt[0] = 0x42001100u;
  s.bt[1] = 0x42001000u;
  s.bt_count = 2;
  s.crc = 0xABu;
  s.valid = true;
  kdash::crash::FormatLine(s, line, sizeof(line));
  TEST_ASSERT_NOT_NULL(strstr(line, "loopTask"));
  TEST_ASSERT_NOT_NULL(strstr(line, "0x42001234"));
  TEST_ASSERT_NOT_NULL(strstr(line, "dump_crc=0xab"));
  TEST_ASSERT_TRUE(strlen(line) < sizeof(line));
  // Backtrace truncation at 8.
  s.bt_count = 100;
  kdash::crash::FormatLine(s, line, sizeof(line));
  TEST_ASSERT_TRUE(strlen(line) < sizeof(line));
}

void test_ops05_expiry_codes(void) {
  TEST_ASSERT_TRUE(kdash::codes::DataGoKrExpired("31"));
  TEST_ASSERT_FALSE(kdash::codes::DataGoKrExpired("30"));
  TEST_ASSERT_FALSE(kdash::codes::DataGoKrExpired(nullptr));
  const char* json = "{\"header\":{\"resultCode\":\"31\",\"resultMsg\":\"DEADLINE\"}}";
  TEST_ASSERT_TRUE(kdash::codes::DataGoKrBodyExpired(json, strlen(json)));
  const char* xml = "<resultCode>31</resultCode>";
  TEST_ASSERT_TRUE(kdash::codes::DataGoKrBodyExpired(xml, strlen(xml)));
  const char* ok = "{\"header\":{\"resultCode\":\"00\"}}";
  TEST_ASSERT_FALSE(kdash::codes::DataGoKrBodyExpired(ok, strlen(ok)));
  // "310" must not match.
  const char* near = "{\"resultCode\":\"310\"}";
  TEST_ASSERT_FALSE(kdash::codes::DataGoKrBodyExpired(near, strlen(near)));
  TEST_ASSERT_FALSE(kdash::codes::DataGoKrBodyExpired(nullptr, 0));
  // Expired flag clears on success and on settings-save unlock.
  kdash::app::AppState st = OpsState();
  auto p = kdash::sched::Provider::KmaNow;
  st.providers[(int)p].auth_blocked = true;
  st.providers[(int)p].auth_expired = true;
  kdash::app::MarkResult(st, p, kdash::Outcome::Ok, 100, true, -1, 0);
  TEST_ASSERT_FALSE(st.providers[(int)p].auth_expired);
  st.providers[(int)p].auth_blocked = true;
  st.providers[(int)p].auth_expired = true;
  kdash::app::ClearAuthBlocks(st);
  TEST_ASSERT_FALSE(st.providers[(int)p].auth_expired);
}

void test_ops05_millis_wrap(void) {
  // (uint32_t)(a-b) comparisons survive the 49.7-day wrap.
  const uint32_t near = 0xFFFFF000u;
  const uint32_t after = 0x00000100u;  // wrapped
  TEST_ASSERT_TRUE((uint32_t)(after - near) < 60000u);
  TEST_ASSERT_TRUE((uint32_t)(near - after) > 60000u);
  // Cycle budget window uses the same idiom.
  const uint32_t start = 0xFFFFFF00u;
  const uint32_t now = 0x00000050u;
  TEST_ASSERT_TRUE((uint32_t)(now - start) < 60000u);
}

void test_ops06_daily_stats(void) {
  kdash::stats::Reset();
  kdash::stats::NoteFetch(kdash::sched::Provider::KmaNow, true);
  kdash::stats::NoteFetch(kdash::sched::Provider::KmaNow, false);
  kdash::stats::NoteFetch((kdash::sched::Provider)99, true);  // ignored
  kdash::stats::NoteWifiReconnect();
  kdash::stats::NotePanel(true);
  kdash::stats::NotePanel(false);
  kdash::stats::NoteNvsWrite();
  const kdash::stats::Counts& c = kdash::stats::Get();
  TEST_ASSERT_EQUAL(1, (int)c.fetch_ok[(int)kdash::sched::Provider::KmaNow]);
  TEST_ASSERT_EQUAL(1, (int)c.fetch_fail[(int)kdash::sched::Provider::KmaNow]);
  TEST_ASSERT_EQUAL(1, (int)c.wifi_reconnects);
  TEST_ASSERT_EQUAL(1, (int)c.panel_full);
  TEST_ASSERT_EQUAL(1, (int)c.panel_fast);
  TEST_ASSERT_EQUAL(1, (int)c.nvs_writes);
  kdash::stats::Reset();
  TEST_ASSERT_EQUAL(0, (int)kdash::stats::Get().wifi_reconnects);
}

void test_ops08_ops_status(void) {
  kdash::portal::OpsSnapshot s;
  snprintf(s.fw, sizeof(s.fw), "1.0.0");
  snprintf(s.reset, sizeof(s.reset), "5");
  s.uptime_sec = 90000;
  s.boots = 3;
  s.crashes = 0;
  s.safe_mode = false;
  s.heap_free = 100000;
  s.heap_largest = 50000;
  s.psram_free = 2000000;
  s.rssi_dbm = -60;
  s.time_verified = true;
  snprintf(s.time_source, sizeof(s.time_source), "NTP");
  s.ntp_stale_h = 5;
  s.providers[1].tls_consec = 3;  // flagged line
  char out[1024];
  const size_t n = kdash::portal::BuildOpsStatus(s, out, sizeof(out));
  TEST_ASSERT_TRUE(n > 0 && n < sizeof(out));
  TEST_ASSERT_NOT_NULL(strstr(out, "ops fw=1.0.0"));
  TEST_ASSERT_NOT_NULL(strstr(out, "p1 "));
  // No secrets in the block.
  TEST_ASSERT_NULL(strstr(out, "ssid"));
  TEST_ASSERT_NULL(strstr(out, "token"));
  // Overflow fails closed.
  char tiny[32];
  TEST_ASSERT_EQUAL(0, kdash::portal::BuildOpsStatus(s, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL(0, kdash::portal::BuildOpsStatus(s, nullptr, 0));
}

void test_ops10_panel_counters(void) {
  kdash::ui::PanelCounters c;
  const int64_t day0 = 1767225600LL;  // 2026-01-01 00:00 UTC
  c.Note(true, day0);
  c.Note(false, day0 + 10);
  TEST_ASSERT_EQUAL(1, (int)c.full_today);
  TEST_ASSERT_EQUAL(1, (int)c.fast_today);
  TEST_ASSERT_EQUAL(1, (int)c.full_total);
  TEST_ASSERT_EQUAL(day0, c.last_full_utc);
  TEST_ASSERT_FALSE(c.NeedsFull(day0 + 3600));
  TEST_ASSERT_TRUE(c.NeedsFull(day0 + 24 * 3600));
  TEST_ASSERT_TRUE(kdash::ui::ShouldForceFull(true, 24));
  TEST_ASSERT_FALSE(kdash::ui::ShouldForceFull(true, 23));
  TEST_ASSERT_FALSE(kdash::ui::ShouldForceFull(false, 48));
  // KST day rollover resets the today counters but keeps totals.
  c.Note(false, day0 + 86400 + 3600);
  TEST_ASSERT_EQUAL(0, (int)c.full_today);
  TEST_ASSERT_EQUAL(1, (int)c.fast_today);
  TEST_ASSERT_EQUAL(1, (int)c.full_total);
  TEST_ASSERT_EQUAL(20454, (int)kdash::ui::KstDayKey(day0 + 9 * 3600));
}

void test_ops10_full_refresh_interval(void) {
  // After 5 fast partials the next refresh must be full (existing policy),
  // and the 24h full-refresh guard is expressed through partials cap.
  kdash::ui::RefreshCaps caps;
  caps.partial_supported = true;
  TEST_ASSERT_EQUAL((int)kdash::ui::RefreshDecision::Partial,
                    (int)kdash::ui::DecideRefresh(true, true, 0, caps));
  TEST_ASSERT_EQUAL((int)kdash::ui::RefreshDecision::Full,
                    (int)kdash::ui::DecideRefresh(true, true,
                        kdash::ui::kMaxPartialsBeforeFull, caps));
}
