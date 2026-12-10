// ADIS ADR firmware — core/time_sync.h
//
// Maps the node's free-running monotonic clock (ticks) onto the common
// UTC-seconds-as-double timebase (Rule 6).
//
// Discipline sources, in priority order (highest wins):
//   Pps    - GNSS 1PPS edge tagged with the UTC second from the receiver
//   Beacon - Sync Master radio beacon carrying a UTC timestamp
//   Rtc    - DS3231 free-running RTC (fallback when no GNSS / no beacon)
//   None   - undisciplined; toUtc() still returns a monotonic estimate
//
// Keeps an affine map  utc = anchorUtc + (tick - anchorTick) * secPerTick  and
// refines secPerTick from successive edges of the SAME source (oscillator
// discipline). Records the current source and an estimated error for the log
// header (Rule 6). Never silently downgrades a good source to a worse one
// unless the good source has gone stale.
//
// Pure: takes ticks and UTC values as numbers; no clock-hardware dependency
// (that is IMonotonicClock in hal/).

#pragma once

#include <cstdint>

namespace adis {

class TimeSync {
 public:
  enum class Source : std::uint8_t { None = 0, Rtc = 1, Beacon = 2, Pps = 3 };

  explicit TimeSync(double nominal_ticks_per_second = 1.0e6)
      : nominal_tps_(nominal_ticks_per_second),
        sec_per_tick_(1.0 / nominal_ticks_per_second) {}

  // Ticks a source may go without an update before a lower-priority source may
  // take over. Default 3 s at nominal rate.
  void setStaleWindowTicks(std::uint64_t ticks) { stale_ticks_ = ticks; }

  // Feed a time fix: at monotonic `tick`, true time was `utc` seconds, from
  // `src`, accurate to +/- `est_err_s`. Returns true if the fix was accepted.
  bool discipline(std::uint64_t tick, double utc, Source src, double est_err_s);

  // Convert any monotonic tick (past or future vs the anchor) to UTC seconds.
  double toUtc(std::uint64_t tick) const;

  bool valid() const { return source_ != Source::None; }
  Source source() const { return source_; }
  double estErrorS() const { return est_err_s_; }
  double secPerTick() const { return sec_per_tick_; }
  std::uint64_t lastTick() const { return anchor_tick_; }

  static int priority(Source s) { return static_cast<int>(s); }

 private:
  bool stale(std::uint64_t now_tick) const {
    return source_ == Source::None ||
           (now_tick - last_update_tick_) > stale_ticks_;
  }

  double nominal_tps_;
  double sec_per_tick_;
  Source source_ = Source::None;
  double est_err_s_ = 0.0;

  // The current anchor is also the most recent fix from source_, so it doubles
  // as the "previous same-source edge" for oscillator slope estimation.
  bool have_anchor_ = false;
  std::uint64_t anchor_tick_ = 0;
  double anchor_utc_ = 0.0;

  std::uint64_t last_update_tick_ = 0;
  std::uint64_t stale_ticks_ = 3u * 1000000u;
};

}  // namespace adis
