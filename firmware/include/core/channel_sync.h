// ADIS ADR firmware — core/channel_sync.h
//
// Data-ready cross-check for a multi-ADS1220 TENSION node sharing one external
// clock (open question #3, resolved — see CLAUDE.md). Channel-0 DRDY is the
// sample clock; at start-up and once a second every device is checked to show
// data-ready when channel 0 does. If a channel falls out of step the current rows
// are FLAGGED and, past a small tolerance of consecutive misses, a FAULT is
// latched (the node then refuses to arm / annotates the log — the drop is never
// hidden, Rule 4).
//
// Framework-free and host-tested (test/test_channel_sync): it takes a data-ready
// bitmask per observation; the DRDY-pin reads that produce the mask live in
// drivers/ads1220_load_adc (dataReadyMask()).

#pragma once

#include <cstdint>

#include "config.h"

namespace adis {

class ChannelSyncMonitor {
 public:
  static constexpr std::uint8_t kMaxChannels = 8;

  explicit ChannelSyncMonitor(
      std::uint8_t channels,
      std::uint8_t miss_tolerance = config::kAds1220SyncMissTolerance)
      : n_(channels > kMaxChannels ? kMaxChannels : channels),
        tol_(miss_tolerance) {
    active_ = (n_ >= kMaxChannels)
                  ? 0xFFu
                  : static_cast<std::uint8_t>((1u << n_) - 1u);
  }

  // One data-ready observation. Bit i set => channel i showed data-ready together
  // with channel 0 (the sample clock, the reference). Returns true if every active
  // channel was ready on this check.
  bool check(std::uint8_t mask) {
    mask &= active_;
    const bool all = (mask == active_);
    for (std::uint8_t i = 0; i < n_; ++i) {
      const bool ready = (mask >> i) & 1u;
      if (ready) {
        miss_[i] = 0;
      } else {
        if (miss_[i] < 0xFF) ++miss_[i];
        if (miss_[i] > tol_) fault_ = true;  // latched until reset()/re-arm
      }
    }
    in_step_ = all;
    ++checks_;
    if (!all) ++flagged_checks_;
    return all;
  }

  bool inStep() const { return in_step_; }
  bool fault() const { return fault_; }
  // Rows captured now carry the out-of-step flag while a check has failed or a
  // fault is latched.
  bool rowsFlagged() const { return !in_step_ || fault_; }
  std::uint8_t missStreak(std::uint8_t ch) const {
    return ch < n_ ? miss_[ch] : 0;
  }
  std::uint8_t channels() const { return n_; }
  std::uint32_t checks() const { return checks_; }
  std::uint32_t flaggedChecks() const { return flagged_checks_; }

  void reset() {
    for (std::uint8_t i = 0; i < kMaxChannels; ++i) miss_[i] = 0;
    fault_ = false;
    in_step_ = true;
    checks_ = 0;
    flagged_checks_ = 0;
  }

 private:
  std::uint8_t n_;
  std::uint8_t tol_;
  std::uint8_t active_ = 0;
  std::uint8_t miss_[kMaxChannels] = {0};
  bool fault_ = false;
  bool in_step_ = true;
  std::uint32_t checks_ = 0;
  std::uint32_t flagged_checks_ = 0;
};

}  // namespace adis
