// ADIS ADR firmware — app/sampling.h
//
// Acquisition concern: owns the role-selected pre-trigger ring buffer, reads
// the HAL sensors to build one sample, and drains queued samples to the log
// sink as framed records. The sample type (MotionSample vs TensionSample) and
// the ring capacity are chosen at compile time from config.h.
//
// SKELETON: sampleOnce() reads through the HAL interfaces (no invented register
// access) and the drain path is real, but the IntervalTimer/DRDY wiring that
// calls sampleOnce() at the sample rate lives in main.cpp and is not yet
// connected to real drivers (see firmware/CLAUDE.md open questions).

#pragma once

#include <cstddef>
#include <cstdint>

#include "core/time_sync.h"
#include "hal/hal.h"

namespace adis {

class Sampler {
 public:
  struct Inputs {
    hal::IMonotonicClock* clock = nullptr;
    TimeSync* time = nullptr;
    hal::IHighGAccel* highg = nullptr;
    hal::IImu* imu = nullptr;
    hal::IBaro* baro = nullptr;
    hal::ILoadAdc* load = nullptr;
  };

  explicit Sampler(const Inputs& in) : in_(in) {}

  bool begin();

  // Read sensors at monotonic `tick`, build a sample, push to the ring.
  // Returns false if the push overran (the sample is counted, never silently
  // dropped — Rule 4). Intended to be called from the sampling ISR (Rule 2).
  bool sampleOnce(std::uint64_t tick);

  // Drain queued samples to the sink as framed records (consumer task, Rule 3).
  // Returns the number of bytes written.
  std::size_t drainToSink(hal::ILogSink& sink);

  // Write a Status record carrying the ring overrun count and high-water mark
  // (Rule 4). Returns true on success.
  bool writeStatus(hal::ILogSink& sink);

  std::uint32_t overruns() const;
  std::size_t ringCapacity() const;
  std::size_t ringStorageBytes() const;
  std::size_t ringHighWater() const;

 private:
  Inputs in_;
  std::uint16_t seq_ = 0;
};

}  // namespace adis
