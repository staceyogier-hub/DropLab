// ADIS ADR firmware — drivers/battery_adc.h
//
// Concrete hal::IBatteryMonitor: pack voltage via the Teensy ADC behind the 2:1
// divider on A8 / pin 22 (1S2P 18650). Uses only documented Arduino analogRead()
// — no register map — so it is a real driver, not a datasheet-dependent one
// (Rule 11). The divider ratio and ADC reference are tunable; the absolute
// accuracy is only as good as the reference and should be trimmed on the bench,
// but it is ample for the low-battery stop threshold (config::kLowBatteryVolts).

#pragma once

#include <cstdint>

#include "hal/sensors.h"

namespace adis {
namespace drivers {

class BatteryAdc : public hal::IBatteryMonitor {
 public:
  explicit BatteryAdc(std::uint8_t pin, float divider = 2.0f, float vref = 3.3f,
                      float full_scale_counts = 1023.0f)
      : pin_(pin), divider_(divider), vref_(vref), fs_(full_scale_counts) {}

  bool readVolts(float& volts) override;

 private:
  std::uint8_t pin_;
  float divider_;
  float vref_;
  float fs_;
};

}  // namespace drivers
}  // namespace adis
