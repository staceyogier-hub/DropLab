// ADIS ADR firmware — core/calibration.h
//
// Per-unit calibration, held in RAM and persisted to a TEXT file on the SD card
// keyed by node id (Rule 8) — never compiled in, so one firmware image serves
// every unit of a role. This module owns the data + the text format + the
// counts->kN maths; the SD read/write is done by main.cpp through the log sink's
// filesystem (the store itself is framework-free and host-tested, Rule 9).
//
// Load-link conversion (ADS1220): kN = (raw_count - zero_count) * kN_per_count.
//   * `cal zero <ch>` captures the current raw count as that channel's zero;
//   * `cal set <ch> <kN_per_count>` sets the scale from a known-load check.
//
// The authoritative format spec is docs/calibration-file.md. In brief: the file
// is CALIB.TXT in the SD root; lines are order-independent; '#' is a comment;
// `node_id` is the BOX roll-call id (e.g. TENSION), NOT a sling-leg id — the
// per-channel SLING-* CSV ids are fixed in firmware (app/sampling.cpp) and the
// zero/scale lines address channels by 0-based index (0..kChannels-1):
//     # ADIS calibration
//     node_id TENSION
//     zero  0 1180
//     scale 0 0.00045210
//     zero  1 1205
//     scale 1 0.00044980

#pragma once

#include <cstddef>
#include <cstdint>

#include "core/sample_record.h"  // kMaxLoadChannels

namespace adis {

struct ChannelCal {
  std::int32_t zero_count = 0;    // raw ADC count at zero load
  float kN_per_count = 0.0f;      // scale; 0 => channel not yet calibrated
};

class CalibrationStore {
 public:
  static constexpr std::uint8_t kChannels = kMaxLoadChannels;

  void reset();

  void setNodeId(const char* id);
  const char* nodeId() const { return node_id_; }
  bool hasNodeId() const { return node_id_[0] != '\0'; }

  void setZeroCount(std::uint8_t ch, std::int32_t count);
  void setScale(std::uint8_t ch, float kN_per_count);
  const ChannelCal& channel(std::uint8_t ch) const;

  // Convert a raw ADC count on `ch` to kN using its zero + scale.
  float toKn(std::uint8_t ch, std::int32_t raw_count) const;

  // True once every active channel [0, active) has a non-zero scale.
  bool calibrated(std::uint8_t active) const;

  // Apply one text line (see format above). Returns false on a malformed line
  // that was recognised as a setting but could not be parsed; true for applied
  // lines, comments and blanks.
  bool applyLine(const char* line);

  // Emit the text form into `out`; returns bytes written (excluding the NUL), or
  // 0 if the buffer is too small.
  std::size_t serialise(char* out, std::size_t cap) const;

 private:
  char node_id_[17] = {0};  // kNameLen (16) + NUL
  ChannelCal ch_[kChannels];
};

}  // namespace adis
