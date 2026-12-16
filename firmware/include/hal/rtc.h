// ADIS ADR firmware — hal/rtc.h
// DS3231 real-time clock interface (timebase fallback). No register values.
#pragma once

namespace adis {
namespace hal {

class IRtc {
 public:
  virtual ~IRtc() = default;
  virtual bool begin() = 0;
  virtual bool readUtc(double& utc) = 0;
};

}  // namespace hal
}  // namespace adis
