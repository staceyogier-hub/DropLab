// ADIS ADR firmware — sim/fake_sensors.h
//
// Header-only fake implementations of the HAL interfaces for the PlatformIO
// `native` env (Rule 9). They let core logic be exercised on the host with
// deterministic, injectable data and no hardware. TEST doubles, not drivers:
// no register sequences, no library calls.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "hal/hal.h"

namespace adis {
namespace sim {

class FakeClock : public hal::IMonotonicClock {
 public:
  explicit FakeClock(double tps = 1.0e6) : tps_(tps) {}
  std::uint64_t ticks() const override { return now_; }
  double ticksPerSecond() const override { return tps_; }
  void advance(std::uint64_t d) { now_ += d; }
  void set(std::uint64_t t) { now_ = t; }

 private:
  std::uint64_t now_ = 0;
  double tps_;
};

class FakeHighG : public hal::IHighGAccel {
 public:
  bool begin() override {
    began_ = true;
    return true;
  }
  bool read(float out[3]) override {
    out[0] = g[0];
    out[1] = g[1];
    out[2] = g[2];
    return began_;
  }
  float g[3] = {0, 0, 1.0f};
  bool began_ = false;
};

class FakeImu : public hal::IImu {
 public:
  bool begin() override {
    began_ = true;
    return true;
  }
  bool read(float accel_g[3], float gyro_dps[3]) override {
    for (int i = 0; i < 3; ++i) {
      accel_g[i] = a[i];
      gyro_dps[i] = w[i];
    }
    return began_;
  }
  float a[3] = {0, 0, 1.0f};
  float w[3] = {0, 0, 0};
  bool began_ = false;
};

class FakeLoadAdc : public hal::ILoadAdc {
 public:
  explicit FakeLoadAdc(std::uint8_t n = 1) : n_(n), kn(n, 0.0f) {}
  bool begin() override {
    began_ = true;
    return true;
  }
  std::uint8_t channels() const override { return n_; }
  bool read(std::uint8_t ch, float& out) override {
    if (ch >= n_) return false;
    out = kn[ch];
    return began_;
  }
  std::uint8_t n_;
  std::vector<float> kn;
  bool began_ = false;
};

// In-memory log sink: collects everything the LogWriter emits so a test (or the
// native capture generator) can inspect or dump the exact byte stream.
class MemoryLogSink : public hal::ILogSink {
 public:
  bool begin() override {
    open_ = true;
    return true;
  }
  bool write(const std::uint8_t* data, std::size_t len) override {
    if (!open_) return false;
    bytes.insert(bytes.end(), data, data + len);
    return true;
  }
  bool flush() override {
    ++flushes;
    return open_;
  }
  bool close() override {
    open_ = false;
    return true;
  }
  bool preallocate(std::uint64_t n) override {
    preallocated = n;
    return true;
  }

  std::vector<std::uint8_t> bytes;
  std::uint64_t preallocated = 0;
  int flushes = 0;
  bool open_ = false;
};

}  // namespace sim
}  // namespace adis
