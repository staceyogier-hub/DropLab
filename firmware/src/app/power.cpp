// ADIS ADR firmware — app/power.cpp
#include "app/power.h"

namespace adis {

bool PowerMonitor::poll() {
  float v = 0.0f;
  if (!battery_.readVolts(v)) return false;
  volts_ = v;
  low_ = (v > 0.0f) && (v < low_volts_);
  return true;
}

}  // namespace adis
