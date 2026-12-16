// ADIS ADR firmware — core/scheduler.h
//
// Sample scheduler: fires a sink once per sample at the configured row rate,
// driven by a monotonic tick source (hal::IMonotonicClock). Each fire carries
// the monotonic tick of that sample, which the sampler converts to UTC via the
// time-sync module (Rule 2: cadence is hardware-timed, never loop()/delay()).
//
//   - On target: app/interval_scheduler wraps Teensy IntervalTimer, whose ISR
//     calls the sink at the period.
//   - On native: ManualSampleScheduler (below) is stepped by the test, so the
//     cadence is deterministic and reproducible.

#pragma once

#include <cstdint>

#include "hal/clock.h"

namespace adis {

// Fired once per scheduled sample with that sample's monotonic tick.
class ISampleSink {
 public:
  virtual ~ISampleSink() = default;
  virtual void onSampleTick(std::uint64_t tick) = 0;
};

class ISampleScheduler {
 public:
  virtual ~ISampleScheduler() = default;
  virtual bool start(std::uint32_t rate_hz, ISampleSink* sink) = 0;
  virtual void stop() = 0;
  virtual bool running() const = 0;
};

// Deterministic scheduler for the native env. The period is derived from the
// tick source's rate so sample ticks are evenly spaced; step() advances exactly
// one period and fires the sink.
class ManualSampleScheduler : public ISampleScheduler {
 public:
  explicit ManualSampleScheduler(const hal::IMonotonicClock& clock)
      : clock_(clock) {}

  bool start(std::uint32_t rate_hz, ISampleSink* sink) override {
    if (rate_hz == 0 || sink == nullptr) return false;
    sink_ = sink;
    period_ticks_ =
        static_cast<std::uint64_t>(clock_.ticksPerSecond() / rate_hz);
    if (period_ticks_ == 0) period_ticks_ = 1;
    next_tick_ = clock_.ticks();
    running_ = true;
    return true;
  }

  void stop() override { running_ = false; }
  bool running() const override { return running_; }

  std::uint64_t periodTicks() const { return period_ticks_; }

  // Fire one sample; returns the tick it fired at.
  std::uint64_t step() {
    const std::uint64_t tick = next_tick_;
    if (running_ && sink_) sink_->onSampleTick(tick);
    next_tick_ += period_ticks_;
    return tick;
  }

  // Fire n samples.
  void step(std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) step();
  }

 private:
  const hal::IMonotonicClock& clock_;
  ISampleSink* sink_ = nullptr;
  bool running_ = false;
  std::uint64_t period_ticks_ = 0;
  std::uint64_t next_tick_ = 0;
};

}  // namespace adis
