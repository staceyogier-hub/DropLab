// ADIS ADR firmware — core/watchdog.h
//
// Main-loop stall detection. The REAL reset on a stalled node is performed by
// the Teensy 4.1 hardware watchdog (programmed in main.cpp with the same timeout
// as here); this class is the framework-free, host-testable model of that
// timing so the timeout logic can be unit-tested (Rule 9) and so the firmware
// can report "time since last loop" over the console.
//
// main.cpp feeds BOTH the hardware watchdog and this detector once per loop; if
// the loop stalls past the timeout the hardware watchdog resets the board, and
// on the next boot the node re-arms onto a fresh file (core/node_state.h).

#pragma once

#include <cstdint>

namespace adis {

class StallDetector {
 public:
  explicit StallDetector(std::uint64_t timeout_ticks)
      : timeout_(timeout_ticks) {}

  // Pet the watchdog: record that the loop ran at `now` (monotonic ticks).
  void feed(std::uint64_t now) {
    last_ = now;
    fed_ = true;
  }

  // True once the loop has not been fed within the timeout.
  bool stalled(std::uint64_t now) const {
    return fed_ && (now - last_) >= timeout_;
  }

  // Ticks since the last feed (0 before the first feed).
  std::uint64_t sinceFeed(std::uint64_t now) const {
    return fed_ ? (now - last_) : 0;
  }

  std::uint64_t timeoutTicks() const { return timeout_; }

 private:
  std::uint64_t timeout_;
  std::uint64_t last_ = 0;
  bool fed_ = false;
};

}  // namespace adis
