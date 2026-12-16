// ADIS ADR firmware — app/power.h
//
// Battery / power monitoring. Reads pack voltage through the HAL battery
// monitor (A8/pin 22, 2:1 divider, 1S2P 18650) and flags a low-battery state.
// No networking, no blocking (Rules 1/3).

#pragma once

#include "hal/sensors.h"

namespace adis {

class PowerMonitor {
 public:
  PowerMonitor(hal::IBatteryMonitor& battery, float low_volts = 3.3f)
      : battery_(battery), low_volts_(low_volts) {}

  // Read the pack voltage and update state. Returns true if the read succeeded.
  bool poll();

  float volts() const { return volts_; }
  bool low() const { return low_; }

 private:
  hal::IBatteryMonitor& battery_;
  float low_volts_;
  float volts_ = 0.0f;
  bool low_ = false;
};

}  // namespace adis
