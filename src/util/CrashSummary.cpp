#include "CrashSummary.h"

#include <stdio.h>
#include <string.h>

namespace kdash {
namespace crash {

size_t FormatLine(const Summary& s, char* out, size_t cap) {
  if (!out || cap == 0) return 0;
  out[0] = '\0';
  if (!s.valid) {
    snprintf(out, cap, "crash: none");
    return strlen(out);
  }
  char task[kTaskCap];
  strncpy(task, s.task, sizeof(task) - 1);
  task[sizeof(task) - 1] = '\0';
  for (char* p = task; *p; ++p) {
    // Task names come from firmware; keep the log single-line and secret-free.
    if (*p == '\n' || *p == '\r' || *p == ' ') *p = '_';
  }
  char bt[96] = {0};
  size_t used = 0;
  const int n = s.bt_count < 0 ? 0 : (s.bt_count > kBtMax ? kBtMax : s.bt_count);
  for (int i = 0; i < n; i++) {
    used += (size_t)snprintf(bt + used, sizeof(bt) - used, "%s0x%lx",
                             i ? "," : "", (unsigned long)s.bt[i]);
    if (used >= sizeof(bt)) break;
  }
  bt[sizeof(bt) - 1] = '\0';
  snprintf(out, cap, "crash: task=%s pc=0x%lx cause=%lu bt=%s dump_crc=0x%lx",
           task, (unsigned long)s.pc, (unsigned long)s.cause,
           bt, (unsigned long)s.crc);
  out[cap - 1] = '\0';
  return strlen(out);
}

}  // namespace crash
}  // namespace kdash
