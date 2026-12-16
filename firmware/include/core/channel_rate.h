// ADIS ADR firmware — core/channel_rate.h
//
// Per-channel measured sample-rate meter for a multi-ADS1220 TENSION node.
//
// Rev B (12 Dec 2026) ties every ADS1220 CLK pin to ground, so each device runs
// on its own internal oscillator (~±2 %) and fires its own DRDY. There is NO
// shared clock, so the old once-a-second "out of step" cross-check
// (core/channel_sync.h, removed) no longer has a reference to check against.
// Instead each channel's ACTUAL rate is measured from the spacing of its own DRDY
// edges and written into the file header (logfmt::HeaderInfo::channel_rate_hz),
// so a capture is self-describing: tools/adr2csv.py resamples the per-channel
// series onto one time grid and reports each channel's measured rate.
//
// Measured rate for a channel = (count-1) / (t_last - t_first) over the UTC-second
// edge times fed to sample(). Framework-free and host-tested
// (test/test_channel_rate); the edge times come from the per-channel DRDY reads in
// drivers/ads1220_load_adc and the sampler (app/sampling.cpp).

#pragma once

#include <cstdint>

#include "core/sample_record.h"  // kMaxLoadChannels

namespace adis {

class ChannelRateMeter {
 public:
  static constexpr std::uint8_t kMaxChannels = kMaxLoadChannels;

  explicit ChannelRateMeter(std::uint8_t channels)
      : n_(channels > kMaxChannels ? kMaxChannels : channels) {}

  // Record one reading on `channel` at its own DRDY-edge UTC time t_s. Readings
  // must be fed in time order per channel (as they are on the wire); an out-of-
  // order or equal timestamp is ignored for the span so the rate never goes
  // negative or infinite.
  void sample(std::uint8_t channel, double t_s) {
    if (channel >= n_) return;
    Ch& c = ch_[channel];
    if (c.count == 0) {
      c.first_s = t_s;
      c.last_s = t_s;
      c.count = 1;
      return;
    }
    if (t_s > c.last_s) c.last_s = t_s;  // only advance the span forward
    ++c.count;
  }

  // Measured rate (Hz) for a channel: (count-1)/(last-first), or 0 if < 2 samples
  // or a non-positive span (not yet measurable).
  float rateHz(std::uint8_t channel) const {
    if (channel >= n_) return 0.0f;
    const Ch& c = ch_[channel];
    const double span = c.last_s - c.first_s;
    if (c.count < 2 || span <= 0.0) return 0.0f;
    return static_cast<float>(static_cast<double>(c.count - 1) / span);
  }

  std::uint32_t count(std::uint8_t channel) const {
    return channel < n_ ? ch_[channel].count : 0u;
  }
  std::uint8_t channels() const { return n_; }

  void reset() {
    for (std::uint8_t i = 0; i < kMaxChannels; ++i) ch_[i] = Ch{};
  }

 private:
  struct Ch {
    double first_s = 0.0;
    double last_s = 0.0;
    std::uint32_t count = 0;
  };
  std::uint8_t n_;
  Ch ch_[kMaxChannels] = {};
};

}  // namespace adis
