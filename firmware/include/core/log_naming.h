// ADIS ADR firmware — core/log_naming.h
//
// Log file naming (open question #10). Each capture is written to its own file
// named "<id>_<index>.BIN", where <id> is the node's roll-call id (reference
// scheme: the reference firmware named files "<nodeId>_<...>") and <index> is a
// monotonic, EEPROM-persisted counter — NOT wrapped, so it never reuses a name.
// The UTC start time lives in the log header (start_utc_us), not the filename,
// because the clock may not be valid at arm; the index guarantees a unique,
// non-destructive name even with no clock.
//
// Framework-free and host-testable: formatLogName() builds the name and
// nextFreeIndex() picks the first index whose name does not already exist, via a
// caller-supplied `exists` predicate (the SD sink on the target; a fake set in
// tests). The firmware opens the chosen name with O_CREAT|O_EXCL so a reset or
// wrap can never truncate an older capture.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace adis {
namespace lognaming {

// Longest name formatLogName can emit: id (<=16) + '_' + up to 10 index digits
// + ".BIN" + NUL. Round up for headroom.
constexpr std::size_t kMaxLogNameLen = 40;
constexpr std::size_t kMaxIdLen = 16;

// A filename-safe id character: ASCII letters, digits, '-' and '_'. Everything
// else (spaces, dots, slashes, non-ASCII) is mapped to '_' so a stray calibration
// node_id can never produce an unopenable or path-traversing name.
inline bool idCharOk(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '_';
}

// Build "<id>_<index>.BIN" into `out`. The id is sanitised (unsafe chars -> '_')
// and capped at kMaxIdLen; an empty/NULL id falls back to "ADRLOG". The index is
// zero-padded to 6 digits for lexical sort (more digits if it ever exceeds that;
// still unique). Returns the string length (excluding NUL), or 0 if it does not
// fit in `cap`.
inline std::size_t formatLogName(char* out, std::size_t cap, const char* id,
                                 std::uint32_t index) {
  if (!out || cap == 0) return 0;
  char safe[kMaxIdLen + 1];
  std::size_t j = 0;
  if (id) {
    for (std::size_t i = 0; id[i] != '\0' && j < kMaxIdLen; ++i) {
      safe[j++] = idCharOk(id[i]) ? id[i] : '_';
    }
  }
  if (j == 0) {  // empty or all-stripped id
    const char* fb = "ADRLOG";
    for (std::size_t i = 0; fb[i] != '\0'; ++i) safe[j++] = fb[i];
  }
  safe[j] = '\0';
  const int n = std::snprintf(out, cap, "%s_%06lu.BIN", safe,
                              static_cast<unsigned long>(index));
  if (n < 0 || static_cast<std::size_t>(n) >= cap) {
    if (cap > 0) out[0] = '\0';
    return 0;
  }
  return static_cast<std::size_t>(n);
}

// First index >= `start` whose formatted name does not already exist, per the
// `exists` predicate (bool(const char* name)). Scans at most `max_scan` indices
// so a card already full of logs cannot spin forever. On success writes the
// chosen index to *used and returns true; returns false if none is free within
// the budget (the caller then raises a fault rather than overwrite).
template <typename ExistsFn>
bool nextFreeIndex(const char* id, std::uint32_t start, ExistsFn exists,
                   std::uint32_t max_scan, std::uint32_t* used) {
  if (!used || max_scan == 0) return false;
  for (std::uint32_t k = 0; k < max_scan; ++k) {
    const std::uint32_t idx = start + k;
    char name[kMaxLogNameLen];
    if (formatLogName(name, sizeof name, id, idx) == 0) return false;
    if (!exists(static_cast<const char*>(name))) {
      *used = idx;
      return true;
    }
  }
  return false;
}

}  // namespace lognaming
}  // namespace adis
