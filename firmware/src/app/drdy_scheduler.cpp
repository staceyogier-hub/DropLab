// ADIS ADR firmware — app/drdy_scheduler.cpp
#include "app/drdy_scheduler.h"

#if defined(ARDUINO)

#include <Arduino.h>

namespace adis {
namespace {
// One active scheduler at a time (the static trampolines need a single target),
// matching IntervalTimerScheduler.
DrdyScheduler* g_active = nullptr;
}  // namespace

void DrdyScheduler::tramp0() { if (g_active) g_active->fire(0); }
void DrdyScheduler::tramp1() { if (g_active) g_active->fire(1); }
void DrdyScheduler::tramp2() { if (g_active) g_active->fire(2); }
void DrdyScheduler::tramp3() { if (g_active) g_active->fire(3); }
void DrdyScheduler::tramp4() { if (g_active) g_active->fire(4); }

bool DrdyScheduler::start(std::uint32_t /*rate_hz*/, ISampleSink* sink) {
  if (running_) return false;
  sink_ = sink;
  g_active = this;
  static void (*const kTramps[kMaxPins])() = {&DrdyScheduler::tramp0,
                                              &DrdyScheduler::tramp1,
                                              &DrdyScheduler::tramp2,
                                              &DrdyScheduler::tramp3,
                                              &DrdyScheduler::tramp4};
  for (std::uint8_t i = 0; i < n_; ++i) {
    pinMode(pins_[i], INPUT);
    // FALLING edge = a fresh conversion is ready (ADS1220 DRDY is active-low).
    attachInterrupt(digitalPinToInterrupt(pins_[i]), kTramps[i], FALLING);
  }
  running_ = true;
  return true;
}

void DrdyScheduler::stop() {
  if (!running_) return;
  for (std::uint8_t i = 0; i < n_; ++i)
    detachInterrupt(digitalPinToInterrupt(pins_[i]));
  running_ = false;
  g_active = nullptr;
}

void DrdyScheduler::fire(std::uint8_t ch) {
  if (ch >= n_) return;
  ++edges_[ch];
  // The frame cadence is driven off the primary (channel-0) edge; the sampler
  // reads every channel and stamps each with its own edge offset (UNVERIFIED on
  // hardware — see drdy_scheduler.h). The other channels' interrupts keep their
  // per-channel edge counts so the wiring is observable.
  if (ch == 0 && sink_) sink_->onSampleTick(clock_.ticks());
}

}  // namespace adis

#endif  // ARDUINO
