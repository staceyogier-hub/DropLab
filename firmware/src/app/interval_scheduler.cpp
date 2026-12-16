// ADIS ADR firmware — app/interval_scheduler.cpp
#include "app/interval_scheduler.h"

#if defined(ARDUINO)

#include <Arduino.h>  // IntervalTimer

namespace adis {
namespace {
// One hardware timer; a single active scheduler drives it (see header).
IntervalTimer g_timer;
IntervalTimerScheduler* g_active = nullptr;
}  // namespace

void IntervalTimerScheduler::trampoline() {
  if (g_active) g_active->fire();
}

void IntervalTimerScheduler::fire() {
  if (sink_) sink_->onSampleTick(clock_.ticks());
}

bool IntervalTimerScheduler::start(std::uint32_t rate_hz, ISampleSink* sink) {
  if (rate_hz == 0 || sink == nullptr) return false;
  sink_ = sink;
  g_active = this;
  const float period_us = 1.0e6f / static_cast<float>(rate_hz);
  running_ = g_timer.begin(trampoline, period_us);
  if (!running_) g_active = nullptr;
  return running_;
}

void IntervalTimerScheduler::stop() {
  g_timer.end();
  running_ = false;
  if (g_active == this) g_active = nullptr;
}

}  // namespace adis

#endif  // ARDUINO
