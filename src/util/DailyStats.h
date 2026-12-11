#pragma once
// OPS-06/10: daily operation counters (portable, RAM only).
// Wired by CycleRunner (fetch outcomes, Wi-Fi reconnects), FramePresenter
// (panel refreshes) and RuntimeStore (NVS writes). main.cpp prints the
// one-line `stats:` summary once a day; soak_report.py --trend (OPS-09)
// derives slopes from the UART log.
#include <stdint.h>

#include "../domain/Types.h"
#include "../power/Schedule.h"

namespace kdash {
namespace stats {

struct Counts {
  uint32_t fetch_ok[(int)sched::Provider::Count] = {};
  uint32_t fetch_fail[(int)sched::Provider::Count] = {};
  uint32_t wifi_reconnects = 0;
  uint32_t panel_full = 0;
  uint32_t panel_fast = 0;
  uint32_t nvs_writes = 0;
};

void NoteFetch(sched::Provider p, bool ok);
void NoteWifiReconnect();
void NotePanel(bool full);
void NoteNvsWrite();
const Counts& Get();
void Reset();

}  // namespace stats
}  // namespace kdash
