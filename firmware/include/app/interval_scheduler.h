// ADIS ADR firmware — app/interval_scheduler.h
//
// Target sample scheduler: wraps the Teensy IntervalTimer so the sink is fired
// from a hardware-timed ISR at the configured row rate (Rule 2 — never
// loop()/delay()). Each fire reads the monotonic clock and passes that tick to
// the sink, which the time-sync module maps to UTC. The IntervalTimer object and
// the ISR trampoline live in the .cpp so this header stays free of Arduino
// includes; it is Teensy-only (the native env uses ManualSampleScheduler).
//
// Only one IntervalTimerScheduler may run at a time (one shared hardware timer).

#pragma once

#include <cstdint>

#include "core/scheduler.h"
#include "hal/clock.h"

namespace adis {

class IntervalTimerScheduler : public ISampleScheduler {
 public:
  explicit IntervalTimerScheduler(const hal::IMonotonicClock& clock)
      : clock_(clock) {}

  bool start(std::uint32_t rate_hz, ISampleSink* sink) override;
  void stop() override;
  bool running() const override { return running_; }

 private:
  static void trampoline();  // IntervalTimer callback (void(void))
  void fire();

  const hal::IMonotonicClock& clock_;
  ISampleSink* sink_ = nullptr;
  bool running_ = false;
};

}  // namespace adis
