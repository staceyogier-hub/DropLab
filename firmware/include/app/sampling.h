// ADIS ADR firmware — app/sampling.h
//
// Acquisition concern. The Sampler is the sample scheduler's sink (Rule 2): on
// each tick it reads the HAL sensors, builds one role-typed sample and pushes it
// into the SPSC ring buffer from interrupt context (Rule 3 — no heap, no String,
// no SD). The main loop drains the ring:
//
//   * before a trigger  -> drainToPretrigger(): samples roll through a fixed
//     PRETRIGGER_S history window (core/pretrigger.h), oldest overwritten;
//   * on a trigger       -> flushPretrigger(writer): the whole history window is
//     written to the log in time order (Rule 7);
//   * after a trigger    -> drainToWriter(writer): samples stream straight out.
//
// The ring only has to absorb SD write-latency bursts, so it is small; the
// rolling history is the PreTrigger window. Overruns are counted in the ring and
// written to the file footer, never hidden (Rule 4).
//
// The sample type (MotionSample vs TensionSample), the channel set and the
// capacities are chosen at compile time from config.h. SKELETON: the Sampler
// reads only through the HAL interfaces (no invented registers, Rule 11); the
// concrete sensor drivers that back those interfaces are not yet written.

#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"
#include "core/channel_rate.h"
#include "core/log_format.h"
#include "core/log_writer.h"
#include "core/scheduler.h"
#include "core/timebase.h"
#include "hal/hal.h"

namespace adis {

class Sampler : public ISampleSink {
 public:
  struct Inputs {
    hal::IMonotonicClock* clock = nullptr;
    Timebase* time = nullptr;
    hal::IHighGAccel* highg = nullptr;
    hal::IImu* imu = nullptr;
    hal::IBaro* baro = nullptr;
    hal::ILoadAdc* load = nullptr;
  };

  explicit Sampler(const Inputs& in) : in_(in) {}

  // Reset the ring/history and bring up the sensors. Returns false if any sensor
  // fails to begin.
  bool begin();

  // Producer (sampling ISR, Rule 2/3): read sensors at monotonic `tick`, build a
  // sample and push to the ring. A rejected push is counted as an overrun in the
  // ring (Rule 4); the sample is never silently dropped.
  void onSampleTick(std::uint64_t tick) override;

  // Per-sample callback invoked by drainToPretrigger for each sample moved, with
  // the trigger-relevant scalars (Rule 7): resultant g from the high-g/IMU accel
  // and the largest active load channel in kN. The NodeController feeds these to
  // the trigger engine. Runs in the consumer (main) context, never the ISR.
  using SampleTap = void (*)(void* ctx, double t_s, float resultant_g,
                             bool have_g, float max_kN, bool have_kN);

  // Consumer (main loop, Rule 3). Drain the ring into the rolling pre-trigger
  // history, invoking `tap` (if non-null) per sample; returns samples moved.
  std::size_t drainToPretrigger(SampleTap tap = nullptr, void* ctx = nullptr);

  // On trigger: write the whole pre-trigger history to the log, oldest first
  // (Rule 7). Returns the number of samples written. Clears the history.
  std::size_t flushPretrigger(LogWriter& writer);

  // After trigger: drain the ring straight to the log. Returns samples written.
  std::size_t drainToWriter(LogWriter& writer);

  // Fill a HeaderInfo's channel_count and channel_names for this role so the log
  // file is self-describing for tools/adr2csv.py. node_id/calibration are left
  // to the caller (they come from the SD calibration file, Rule 8).
  void describeChannels(logfmt::HeaderInfo& h) const;

  // Number of channel floats this role logs per sample (compile-time constant).
  static constexpr std::uint16_t channelCount() {
#if ADIS_ROLE == ADIS_ROLE_TENSION
    return config::kLoadChannels;  // one per active load link (Rule 5)
#else
    return 10;  // high-g xyz, imu xyz, gyro xyz, baro alt
#endif
  }
  static const char* channelName(std::uint16_t index);

  // Per-channel MEASURED sample rate (Hz) seen so far, from each channel's own
  // DRDY-edge timestamps (TENSION; 0 for motion roles or an out-of-range index).
  // The caller stamps these into the log header (channel_rate_hz), and
  // tools/adr2csv.py also recomputes the rate from the logged timestamps.
  float channelRateHz(std::uint16_t channel) const;

  std::uint32_t overruns() const;
  std::size_t ringCapacity() const;
  std::size_t ringStorageBytes() const;
  std::size_t ringHighWater() const;
  std::size_t pretriggerCapacity() const;
  std::size_t pretriggerSize() const;
  std::size_t pretriggerStorageBytes() const;

 private:
  Inputs in_;
  std::uint16_t seq_ = 0;
#if ADIS_ROLE == ADIS_ROLE_TENSION
  // Measures each load channel's real rate from its own DRDY-edge timestamps
  // (Rev B: independent internal oscillators). Fed in onSampleTick.
  ChannelRateMeter rate_meter_{config::kLoadChannels};
#endif
};

}  // namespace adis
