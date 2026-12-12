// ADIS ADR firmware — app/drdy_scheduler.h
//
// Sample scheduler for FORCE nodes (CANOPY / EXTRACT / TENSION): the ADS1220 DRDY
// falling edge is the sample clock (open question #3, resolved — see CLAUDE.md),
// NOT an IntervalTimer tick. It attaches a FALLING interrupt on the channel-0 DRDY
// pin; each edge timestamps with the monotonic clock and fires the sink's
// onSampleTick(), which reads the converter(s) and the IMU on that same edge and
// rings the sample (Rule 2/3). The row rate is therefore the converter's true
// rate; tools/adr2csv.py resamples to a uniform grid and reports it.
//
// Drop-in ISampleScheduler alongside IntervalTimerScheduler (STRUCT keeps the
// IntervalTimer). Teensy-only; one instance at a time (a single static trampoline
// target, like IntervalTimerScheduler). The sampling interrupt must be the highest
// priority and lives on SPI; the radio is on SPI1 in the main loop, so radio
// traffic never delays a sample (open question #7).

#pragma once

#include <cstdint>

#include "core/scheduler.h"
#include "hal/clock.h"

namespace adis {

class DrdyScheduler : public ISampleScheduler {
 public:
  DrdyScheduler(const hal::IMonotonicClock& clock, std::uint8_t drdy_pin)
      : clock_(clock), drdy_pin_(drdy_pin) {}

  // rate_hz is informational only (the real cadence is the DRDY edge).
  bool start(std::uint32_t rate_hz, ISampleSink* sink) override;
  void stop() override;
  bool running() const override { return running_; }

 private:
  static void trampoline();  // attachInterrupt callback (void(void))
  void fire();

  const hal::IMonotonicClock& clock_;
  std::uint8_t drdy_pin_;
  ISampleSink* sink_ = nullptr;
  bool running_ = false;
};

}  // namespace adis
