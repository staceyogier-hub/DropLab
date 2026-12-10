// ADIS ADR firmware — app/teensy_clock.h
//
// Concrete hal::IMonotonicClock for the Teensy 4.1: a free-running 1 MHz
// monotonic microsecond counter, extended to 64 bits so it never wraps over a
// capture (micros() alone wraps every ~71 min). The extension is updated inside
// a short interrupt mask that saves/restores PRIMASK, so it is safe to call from
// both the sampling ISR and the main loop (Rule 2/3). Teensy-only (guarded by
// ARDUINO); the native env uses a fake clock from sim/.
//
// Rule 11: uses only documented Arduino (micros()) and the standard ARMv7-M
// PRIMASK save/disable/restore sequence (mrs/cpsid/cpsie) — no invented register
// access. Saving and restoring PRIMASK (rather than a bare enable) keeps the
// critical section safe when called from inside an ISR, where IRQs are already
// masked.

#pragma once

#if defined(ARDUINO)

#include <Arduino.h>

#include <cstdint>

#include "hal/clock.h"

namespace adis {

class TeensyClock : public hal::IMonotonicClock {
 public:
  std::uint64_t ticks() const override {
    std::uint32_t primask;
    __asm__ volatile("mrs %0, primask" : "=r"(primask));  // save IRQ state
    __asm__ volatile("cpsid i" ::: "memory");             // mask IRQs
    const std::uint32_t now = micros();
    if (now < last_us_) high_ += 0x100000000ULL;  // 32-bit wrap carry
    last_us_ = now;
    const std::uint64_t t = high_ + now;
    if (!primask) __asm__ volatile("cpsie i" ::: "memory");  // restore if was on
    return t;
  }

  double ticksPerSecond() const override { return 1.0e6; }

 private:
  mutable std::uint32_t last_us_ = 0;
  mutable std::uint64_t high_ = 0;  // accumulated wraps << 32
};

}  // namespace adis

#endif  // ARDUINO
