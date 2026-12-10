// ADIS ADR firmware — app/drdy_scheduler.cpp
#include "app/drdy_scheduler.h"

#if defined(ARDUINO)

#include <Arduino.h>

namespace adis {
namespace {
// One active scheduler at a time (the static trampoline needs a single target),
// matching IntervalTimerScheduler.
DrdyScheduler* g_active = nullptr;
}  // namespace

bool DrdyScheduler::start(std::uint32_t /*rate_hz*/, ISampleSink* sink) {
  if (running_) return false;
  sink_ = sink;
  g_active = this;
  pinMode(drdy_pin_, INPUT);
  // FALLING edge = a fresh conversion is ready (ADS1220 DRDY is active-low).
  attachInterrupt(digitalPinToInterrupt(drdy_pin_), &DrdyScheduler::trampoline,
                  FALLING);
  running_ = true;
  return true;
}

void DrdyScheduler::stop() {
  if (!running_) return;
  detachInterrupt(digitalPinToInterrupt(drdy_pin_));
  running_ = false;
  g_active = nullptr;
}

void DrdyScheduler::trampoline() {
  if (g_active) g_active->fire();
}

void DrdyScheduler::fire() {
  if (sink_) sink_->onSampleTick(clock_.ticks());  // timestamp + read on the edge
}

}  // namespace adis

#endif  // ARDUINO
