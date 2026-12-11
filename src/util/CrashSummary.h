#pragma once
// OPS-03: crash summary formatter (portable, no secrets).
// Only task name, PC, cause and backtrace PCs leave the device in the
// one-line UART log; registers and memory contents never do.
#include <stddef.h>
#include <stdint.h>

namespace kdash {
namespace crash {

inline constexpr size_t kTaskCap = 16;
inline constexpr int kBtMax = 8;
inline constexpr size_t kLineCap = 128;

struct Summary {
  char task[kTaskCap] = {0};
  uint32_t pc = 0;
  uint32_t cause = 0;
  uint32_t bt[kBtMax] = {0};
  int bt_count = 0;
  uint32_t crc = 0;  // coredump image checksum (identifies the dump, not its content)
  bool valid = false;
};

// "crash: task=<name> pc=0x... cause=<n> bt=0x..,.. dump_crc=0x..."
// Always NUL-terminated; backtrace is truncated to kBtMax entries.
size_t FormatLine(const Summary& s, char* out, size_t cap);

}  // namespace crash
}  // namespace kdash
