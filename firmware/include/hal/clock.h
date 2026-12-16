// ADIS ADR firmware — hal/clock.h
// Monotonic clock interface. No Arduino, no register values (Rule 9/11).
#pragma once

#include <cstdint>

namespace adis {
namespace hal {

// Free-running monotonic clock. On the Teensy this wraps micros64() / the DWT
// cycle counter; in tests a fake advances it explicitly.
class IMonotonicClock {
 public:
  virtual ~IMonotonicClock() = default;
  virtual std::uint64_t ticks() const = 0;
  virtual double ticksPerSecond() const = 0;
};

}  // namespace hal
}  // namespace adis
