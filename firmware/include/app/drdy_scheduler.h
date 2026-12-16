// ADIS ADR firmware — app/drdy_scheduler.h
//
// Sample scheduler for FORCE nodes (CANOPY / EXTRACT / TENSION): the ADS1220 DRDY
// falling edge is the sample clock (Rev B — see CLAUDE.md / config.h), NOT an
// IntervalTimer tick. Each DRDY edge timestamps with the monotonic clock and fires
// the sink's onSampleTick(), which reads the converter(s) on that edge and rings
// the sample (Rule 2/3). The row rate is therefore the converter's true rate;
// tools/adr2csv.py resamples to a uniform grid and reports it.
//
// Rev B TENSION (12 Dec 2026): the five ADS1220s have their CLK pins tied to
// ground, so each runs on its OWN internal oscillator and asserts its OWN DRDY.
// This scheduler therefore attaches a FALLING interrupt on EACH channel's DRDY pin
// (board_pins::kLoadAdcDrdy = 15/23/24/25/28) — "its own DRDY interrupt per
// channel". The frame cadence is driven off the primary (channel-0) edge; every
// channel's edges are counted so the per-channel wiring is observable. Capturing
// each channel's INDEPENDENT edge TIME into the per-channel log timestamp is a
// hardware-day item (the host path injects per-channel skew via the fake sensor's
// edgeOffsetS to exercise the log/convert/rate machinery). CANOPY/EXTRACT have one
// load channel, so they attach a single DRDY.
//
// Drop-in ISampleScheduler alongside IntervalTimerScheduler (STRUCT keeps the
// IntervalTimer). Teensy-only; one instance at a time (static trampolines, like
// IntervalTimerScheduler). The sampling interrupt must be the highest priority and
// lives on SPI; the radio is on SPI1 in the main loop, so radio traffic never
// delays a sample (open question #7).

#pragma once

#include <cstdint>

#include "core/sample_record.h"  // kMaxLoadChannels
#include "core/scheduler.h"
#include "hal/clock.h"

namespace adis {

class DrdyScheduler : public ISampleScheduler {
 public:
  static constexpr std::uint8_t kMaxPins = kMaxLoadChannels;  // 5

  // Single-DRDY (CANOPY / EXTRACT): one load channel, one interrupt.
  DrdyScheduler(const hal::IMonotonicClock& clock, std::uint8_t drdy_pin)
      : clock_(clock), n_(1) {
    pins_[0] = drdy_pin;
    for (std::uint8_t i = 1; i < kMaxPins; ++i) pins_[i] = 0;
  }

  // Multi-DRDY (TENSION Rev B): one interrupt per channel on its own DRDY pin.
  DrdyScheduler(const hal::IMonotonicClock& clock, const std::uint8_t* drdy_pins,
                std::uint8_t n)
      : clock_(clock), n_(n == 0 ? 1 : (n > kMaxPins ? kMaxPins : n)) {
    for (std::uint8_t i = 0; i < kMaxPins; ++i)
      pins_[i] = (drdy_pins && i < n_) ? drdy_pins[i] : 0;
  }

  // rate_hz is informational only (the real cadence is the DRDY edge).
  bool start(std::uint32_t rate_hz, ISampleSink* sink) override;
  void stop() override;
  bool running() const override { return running_; }

  // Edges seen on channel `ch` (diagnostic / per-channel wiring proof).
  std::uint32_t edgeCount(std::uint8_t ch) const {
    return ch < n_ ? edges_[ch] : 0u;
  }
  std::uint8_t channels() const { return n_; }

 private:
  // attachInterrupt needs a void(void) target and cannot pass context, so there is
  // one trampoline per possible channel; each calls fire(ch) on the active one.
  static void tramp0();
  static void tramp1();
  static void tramp2();
  static void tramp3();
  static void tramp4();
  void fire(std::uint8_t ch);

  const hal::IMonotonicClock& clock_;
  std::uint8_t pins_[kMaxPins];
  std::uint8_t n_;
  ISampleSink* sink_ = nullptr;
  bool running_ = false;
  volatile std::uint32_t edges_[kMaxPins] = {0, 0, 0, 0, 0};
};

}  // namespace adis
