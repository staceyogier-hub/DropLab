// ADIS ADR firmware — app/fake_target_sensors.h
//
// On-TARGET fake sensors, selected by the -D ADIS_FAKE_SENSORS build flag, so a
// board with no sensors fitted still runs the full acquisition + logging path on
// the bench (the bench procedure in docs/bench-procedure.md). These are benign,
// allocation-free constants (az = 1 g, zero rates, constant altitude, zero load,
// nominal battery) so the sampling path stays Rule-3 clean; the operator drives
// a capture with the console `mark`. They are NOT drivers and carry no identity
// — `selftest` reports them as FAKE. Never built into a flight image.

#pragma once

#include <cstdint>

#include "hal/sensors.h"

namespace adis {
namespace faketarget {

class FakeHighG : public hal::IHighGAccel {
 public:
  bool begin() override { return true; }
  bool read(float o[3]) override {
    o[0] = 0.0f; o[1] = 0.0f; o[2] = 1.0f;  // 1 g down, at rest
    return true;
  }
};

class FakeImu : public hal::IImu {
 public:
  bool begin() override { return true; }
  bool read(float a[3], float g[3]) override {
    a[0] = 0.0f; a[1] = 0.0f; a[2] = 1.0f;
    g[0] = 0.0f; g[1] = 0.0f; g[2] = 0.0f;
    return true;
  }
};

class FakeBaro : public hal::IBaro {
 public:
  bool begin() override { return true; }
  bool readAltitude(float& alt_m) override {
    alt_m = 100.0f;
    return true;
  }
};

class FakeLoadAdc : public hal::ILoadAdc {
 public:
  explicit FakeLoadAdc(std::uint8_t n) : n_(n ? n : 1) {}
  bool begin() override { return true; }
  std::uint8_t channels() const override { return n_; }
  bool read(std::uint8_t ch, float& kN) override {
    if (ch >= n_) return false;
    kN = 0.0f;  // zero load at rest
    return true;
  }

 private:
  std::uint8_t n_;
};

class FakeBattery : public hal::IBatteryMonitor {
 public:
  bool readVolts(float& volts) override {
    volts = 4.0f;  // healthy nominal pack voltage
    return true;
  }
};

}  // namespace faketarget
}  // namespace adis
