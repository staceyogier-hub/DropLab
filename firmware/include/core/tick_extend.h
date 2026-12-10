// ADIS ADR firmware — core/tick_extend.h
//
// The one piece of logic that makes the whole timing path survive the Teensy
// micros() rollover: a free-running 32-bit microsecond counter wraps every
// 2^32 us (~71.58 min), so it is extended here to a monotonic 64-bit tick that
// does not wrap for ~584,000 years. Everything downstream (timestamps, the PPS
// least-squares fit, the pre-trigger window, the holdover error bound) only
// ever sees the 64-bit value, so none of them has to reason about the wrap.
//
// This is framework-free and host-tested (test/test_timebase_wrap) precisely
// because it is load-bearing: a naive 32-bit cast steps BACKWARDS at the wrap,
// which would corrupt a timestamp and the fit silently. app/teensy_clock.h wraps
// one of these inside a PRIMASK critical section so update() is safe to call from
// both the sampling ISR and the main loop; the wrap arithmetic itself lives here
// so it can be proven on the host without Arduino.
//
// Contract: update() MUST be called at least once per 2^32 us (~71 min) — i.e.
// at the sample rate and every main loop — so no more than a single wrap can
// occur between two calls. The firmware calls it every sample (>=500 Hz).

#pragma once

#include <cstdint>

namespace adis {

// Extends a wrapping 32-bit microsecond counter to a monotonic 64-bit tick.
// Single logical owner (the clock); the caller provides any mutual exclusion.
class TickExtender {
 public:
  // Feed the latest raw 32-bit micros() value; returns the monotonic 64-bit
  // tick. Each time the raw value is below the previous one a full 2^32 is
  // carried into the high word, so the result never decreases.
  std::uint64_t update(std::uint32_t now_us) {
    if (now_us < last_us_) high_ += kWrap;  // 32-bit rollover carry
    last_us_ = now_us;
    return high_ + now_us;
  }

  // Last 64-bit value without advancing (for assertions/tests).
  std::uint64_t value() const { return high_ + last_us_; }

  void reset() {
    last_us_ = 0;
    high_ = 0;
  }

 private:
  static constexpr std::uint64_t kWrap = 0x1'0000'0000ULL;  // 2^32
  std::uint32_t last_us_ = 0;
  std::uint64_t high_ = 0;  // accumulated wraps << 32
};

}  // namespace adis
