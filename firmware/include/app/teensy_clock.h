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

#include "core/tick_extend.h"
#include "hal/clock.h"

namespace adis {

class TeensyClock : public hal::IMonotonicClock {
 public:
  std::uint64_t ticks() const override {
    std::uint32_t primask;
    __asm__ volatile("mrs %0, primask" : "=r"(primask));  // save IRQ state
    __asm__ volatile("cpsid i" ::: "memory");             // mask IRQs
    // The 32->64-bit wrap arithmetic is the host-tested core::TickExtender
    // (test/test_timebase_wrap); this layer only adds the PRIMASK critical
    // section so the read-modify-write is atomic across the sampling ISR and
    // the main loop (Rule 2/3).
    const std::uint64_t t = ext_.update(micros());
    if (!primask) __asm__ volatile("cpsie i" ::: "memory");  // restore if was on
    return t;
  }

  double ticksPerSecond() const override { return 1.0e6; }

 private:
  mutable TickExtender ext_;
};

}  // namespace adis

#endif  // ARDUINO
