// ADIS ADR firmware — hal/gnss.h
// NEO-M9N GNSS + 1PPS interface. No Arduino, no register values.
#pragma once

namespace adis {
namespace hal {

// The driver parses fixes over UART; PPS edges are timestamped against
// IMonotonicClock by an ISR and fed to the time-sync module.
class IGnss {
 public:
  virtual ~IGnss() = default;
  virtual bool begin() = 0;
  virtual bool poll() = 0;                  // service UART; true if new data
  virtual bool latestUtc(double& utc) = 0;  // UTC seconds of the last fix
  virtual bool hasFix() const = 0;
  virtual bool velocityDown(float& vz_mps) = 0;  // sign convention: see driver
  virtual bool altitude(float& alt_m) = 0;
};

}  // namespace hal
}  // namespace adis
