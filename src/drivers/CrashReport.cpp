#include "CrashReport.h"

#if defined(ARDUINO) && defined(KDASH_BOARD_E1001)
#include <esp_core_dump.h>
#include <string.h>

#include "../boot/SerialLog.h"
#include "../util/CrashSummary.h"

namespace kdash {
namespace crash {
namespace {

// 64B RTC slot: survives deep sleep, cleared on POWERON by BootTrackReset's
// magic check below.
RTC_NOINIT_ATTR char g_last_crash[64];
RTC_NOINIT_ATTR uint32_t g_crash_magic;
constexpr uint32_t kCrashMagic = 0x43525348u;

}  // namespace

const char* LastCrashText() {
  if (g_crash_magic != kCrashMagic) return "";
  g_last_crash[sizeof(g_last_crash) - 1] = '\0';
  return g_last_crash;
}

bool HandleBootCrash() {
  if (g_crash_magic != kCrashMagic) {
    g_crash_magic = kCrashMagic;
    g_last_crash[0] = '\0';
  }
  if (esp_core_dump_image_check() != ESP_OK) return false;
  Summary s;
  esp_core_dump_summary_t raw;
  memset(&raw, 0, sizeof(raw));
  if (esp_core_dump_get_summary(&raw) == ESP_OK) {
    s.valid = true;
    strncpy(s.task, raw.exc_task, sizeof(s.task) - 1);
    s.pc = raw.exc_pc;
    s.cause = raw.ex_info.exc_cause;
    const int n = (int)raw.exc_bt_info.depth;
    s.bt_count = n < 0 ? 0 : (n > kBtMax ? kBtMax : n);
    const int avail = (int)(sizeof(raw.exc_bt_info.bt) / sizeof(raw.exc_bt_info.bt[0]));
    for (int i = 0; i < s.bt_count && i < avail; i++) s.bt[i] = raw.exc_bt_info.bt[i];
  } else {
    s.valid = true;
    strncpy(s.task, "unknown", sizeof(s.task) - 1);
  }
  size_t addr = 0, size = 0;
  if (esp_core_dump_image_get(&addr, &size) == ESP_OK) s.crc = (uint32_t)(size & 0xFFFFFFFFu);
  char line[kLineCap];
  FormatLine(s, line, sizeof(line));
  KDASH_LOG.println(line);
  // Keep a short human hint for the device tab and /status.
  snprintf(g_last_crash, sizeof(g_last_crash), "%.15s@0x%lx", s.task[0] ? s.task : "unknown",
           (unsigned long)s.pc);
  esp_core_dump_image_erase();
  return true;
}

}  // namespace crash
}  // namespace kdash
#else
namespace kdash {
namespace crash {
bool HandleBootCrash() { return false; }
const char* LastCrashText() { return ""; }
}  // namespace crash
}  // namespace kdash
#endif
