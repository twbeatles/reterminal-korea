#pragma once
// OPS-03: coredump summary-and-erase adapter.
// Reads the flash coredump once at boot, keeps a 64B text summary in RTC
// NOINIT for the device tab and /status, then erases the dump so the RAM
// copy (which may hold keys/tokens) does not linger in flash.
// Full register/memory contents are never logged or served.
#include <stddef.h>

namespace kdash {
namespace crash {

// Call once at boot, after BootTrackReset(). Returns true when a dump was
// found, summarized and erased.
bool HandleBootCrash();

// Last boot's one-line summary ("task@pc"), or "" when none. Host stub "".
const char* LastCrashText();

}  // namespace crash
}  // namespace kdash
