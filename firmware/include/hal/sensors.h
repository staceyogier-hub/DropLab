// ADIS ADR firmware — hal/sensors.h
// Motion / load / power sensor interfaces. No Arduino, no register values.
#pragma once

#include <cstdint>

namespace adis {
namespace hal {

// ADXL375 high-g accelerometer (SPI). Resultant is derived by the caller.
class IHighGAccel {
 public:
  virtual ~IHighGAccel() = default;
  virtual bool begin() = 0;
  virtual bool read(float out_g[3]) = 0;  // x,y,z in g
};

// ISM330DHCX IMU (SPI). Behind an interface so it can be swapped.
class IImu {
 public:
  virtual ~IImu() = default;
  virtual bool begin() = 0;
  virtual bool read(float accel_g[3], float gyro_dps[3]) = 0;
};

// BMP390 barometric pressure / altitude (I2C).
class IBaro {
 public:
  virtual ~IBaro() = default;
  virtual bool begin() = 0;
  virtual bool readAltitude(float& alt_m) = 0;
};

// ADS1220 load-link ADC (SPI). One instance may front several CS-selected
// channels; channels() reports how many are active.
class ILoadAdc {
 public:
  virtual ~ILoadAdc() = default;
  virtual bool begin() = 0;
  virtual std::uint8_t channels() const = 0;
  virtual bool read(std::uint8_t channel, float& kN) = 0;
};

// Battery voltage monitor (ADC behind a 2:1 divider on A8/pin 22).
class IBatteryMonitor {
 public:
  virtual ~IBatteryMonitor() = default;
  virtual bool readVolts(float& volts) = 0;
};

}  // namespace hal
}  // namespace adis
