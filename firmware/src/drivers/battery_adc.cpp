// ADIS ADR firmware — drivers/battery_adc.cpp
#include "drivers/battery_adc.h"

#if defined(ARDUINO)

#include <Arduino.h>

namespace adis {
namespace drivers {

bool BatteryAdc::readVolts(float& volts) {
  const int raw = analogRead(pin_);
  if (raw < 0) return false;
  volts = (static_cast<float>(raw) / fs_) * vref_ * divider_;
  return true;
}

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
