#include "EspClockSync.h"

#if defined(ARDUINO) && defined(KDASH_BOARD_E1001)
#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <esp_sntp.h>
#include <esp_timer.h>
#include <sys/time.h>
#include <time.h>

#include "../boot/SerialLog.h"
#include "ClockBootstrap.h"
#include "Watchdog.h"
#include "Pcf8563_esp32.h"

namespace kdash {
namespace clock {
namespace {
Decision g_time;
std::atomic<uint32_t> g_ntp_notifications{0};
uint32_t g_last_ntp_attempt_ms = 0;
bool g_attempted_ntp = false;
bool g_rtc_seeded = false;
uint32_t g_clock_applies = 0, g_rtc_writes = 0;
int64_t g_last_ntp_us = 0;  // OPS-07: last successful NTP notification
bool g_stale_logged = false;
}  // namespace

void NtpSynchronized(struct timeval* tv) {
  if (tv && tv->tv_sec >= KDASH_BUILD_EPOCH) {
    g_ntp_notifications.fetch_add(1, std::memory_order_relaxed);
    g_last_ntp_us = esp_timer_get_time();
    g_stale_logged = false;
  }
}

long NtpStaleHours() {
  if (!g_last_ntp_us) return -1;  // never synchronized this boot
  const int64_t dt = esp_timer_get_time() - g_last_ntp_us;
  if (dt < 0) return 0;
  return (long)(dt / 3600000000LL);
}

class EspClockPlatform : public clock::IClockPlatform {
 public:
  bool ReadRtc(int64_t& epoch, bool& vl) override {
    return pcf::ReadRtcUtc(epoch, vl);
  }
  bool TrustedNtpUtc(int64_t& epoch) override {
    epoch = (int64_t)time(nullptr);
    return g_ntp_notifications.load(std::memory_order_relaxed) != 0 &&
           epoch >= KDASH_BUILD_EPOCH;
  }
  bool SyncNtp(int64_t& epoch) override {
    if (WiFi.status() != WL_CONNECTED) return false;
    const uint32_t before = g_ntp_notifications.load(std::memory_order_relaxed);
    // API verified in the installed ESP-IDF esp_sntp.h; this notification
    // follows an actual SNTP update, unlike checking an RTC-seeded epoch.
    sntp_set_time_sync_notification_cb(NtpSynchronized);
    // configTime restarts the SNTP client: call it once. Repeating it on
    // every retry would reset the client's backoff and postpone the sync.
    static bool sntp_begun = false;
    if (!sntp_begun) {
      configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
      sntp_begun = true;
    }
    const uint32_t start = millis();
    while (g_ntp_notifications.load(std::memory_order_relaxed) == before &&
           (uint32_t)(millis() - start) < 15000) {
      wdt::Feed();  // 최대 15초 대기: 와치독은 살리고 타임아웃으로 정상 종료한다
      delay(200);
    }
    epoch = (int64_t)time(nullptr);
    return g_ntp_notifications.load(std::memory_order_relaxed) != before &&
           epoch >= KDASH_BUILD_EPOCH;
  }
  bool ApplyUtc(int64_t epoch) override {
    if (g_rtc_seeded) return true;
    ++g_clock_applies;
    struct timeval tv = {};
    tv.tv_sec = (time_t)epoch;
    g_rtc_seeded = settimeofday(&tv, nullptr) == 0;
    return g_rtc_seeded;
  }
  bool WriteRtc(int64_t epoch) override {
    ++g_rtc_writes;
    return pcf::WriteRtcUtc(epoch);
  }
};

bool SyncClock(bool wifi_ready, app::AppState& state) {
  EspClockPlatform platform;
  const uint32_t cadence =
      g_ntp_notifications.load(std::memory_order_relaxed) ? 6u * 3600 * 1000
                                                        : 30u * 60 * 1000;
  const bool attempt = wifi_ready && (!g_attempted_ntp ||
      (uint32_t)(millis() - g_last_ntp_attempt_ms) >= cadence);
  if (attempt) {
    g_attempted_ntp = true;
    g_last_ntp_attempt_ms = millis();
  }
  g_time = clock::BootstrapClock(platform, KDASH_BUILD_EPOCH, attempt);
  state.time_verified = g_time.verified;
  const char* source = g_time.source == clock::Source::Ntp ? "NTP" :
                       g_time.source == clock::Source::Rtc ? "RTC" : "NONE";
  struct timeval current = {};
  gettimeofday(&current, nullptr);
  KDASH_LOG.printf("time: source=%s verified=%d utc=%lld usec=%ld applies=%lu rtc_writes=%lu ntp=%lu\n",
      source, (int)g_time.verified, (long long)current.tv_sec, (long)current.tv_usec,
      (unsigned long)g_clock_applies, (unsigned long)g_rtc_writes,
      (unsigned long)g_ntp_notifications.load(std::memory_order_relaxed));
  // OPS-07: verified decision stays, but surface a stale sync (>72h).
  const long stale_h = NtpStaleHours();
  if (stale_h > 72 && !g_stale_logged) {
    g_stale_logged = true;
    KDASH_LOG.printf("time: ntp_stale hours=%ld\n", stale_h);
  }
  return g_time.verified;
}

Decision LastDecision() { return g_time; }

}  // namespace clock
}  // namespace kdash
#else
// Host/CI guard: RTC/NTP hardware needs the ESP32 toolchain.
namespace kdash {
namespace clock {
long NtpStaleHours() { return -1; }
}  // namespace clock
}  // namespace kdash
#endif
