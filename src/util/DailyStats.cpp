#include "DailyStats.h"

namespace kdash {
namespace stats {
namespace {
Counts g_counts;
}  // namespace

void NoteFetch(sched::Provider p, bool ok) {
  const int i = (int)p;
  if (i < 0 || i >= (int)sched::Provider::Count) return;
  if (ok) ++g_counts.fetch_ok[i];
  else ++g_counts.fetch_fail[i];
}

void NoteWifiReconnect() { ++g_counts.wifi_reconnects; }
void NotePanel(bool full) {
  if (full) ++g_counts.panel_full;
  else ++g_counts.panel_fast;
}
void NoteNvsWrite() { ++g_counts.nvs_writes; }
const Counts& Get() { return g_counts; }
void Reset() { g_counts = Counts{}; }

}  // namespace stats
}  // namespace kdash
