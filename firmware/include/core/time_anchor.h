// ADIS ADR firmware — core/time_anchor.h
//
// Boot-time timebase anchoring from the DS3231 RTC fallback (open question #12,
// timebase plumbing). This is the honest glue between hal::IRtc and the
// disciplined Timebase (Rule 6): the clock is anchored to the RTC's absolute
// UTC *only when the RTC actually returns a reading*.
//
// Why this exists. The RTC is the lowest-priority time source — used only when
// neither GNSS PPS nor the Sync Master beacon has a lock (see Timebase). A
// freshly constructed Timebase honestly reports its estimated error as
// "unknown" (1e9 s) until something disciplines it. Feeding it a *fabricated*
// absolute time (e.g. onRtc(tick, 0.0)) is worse than feeding it nothing: it
// anchors the clock to a meaningless epoch AND replaces the honest "unknown"
// error with the RTC's advertised bound (config::kRtcErrorS, ~1 s), so a
// capture written with no real clock would claim RTC-grade time quality it does
// not have. anchorFromRtc() only calls Timebase::onRtc() when IRtc::readUtc()
// reports a valid reading, so an absent / unwritten / battery-dead RTC leaves
// the timebase "unknown" rather than confidently wrong.
//
// Framework-free and host-testable. The real DS3231 driver (drivers/, when its
// datasheet is in hand — Rule 11) implements hal::IRtc::readUtc() to return
// true with a real UTC; until then NullRtc returns false and nothing is
// anchored. No register values or RTC behaviour are invented here.

#pragma once

#include <cstdint>

#include "hal/rtc.h"
#include "core/timebase.h"

namespace adis {

// A null RTC: no device, no reading. Stands in for the DS3231 until its driver
// is written (Rule 11 — no invented register access). readUtc() always fails,
// so the timebase is never anchored to a fabricated absolute time.
class NullRtc : public hal::IRtc {
 public:
  bool begin() override { return false; }
  bool readUtc(double& /*utc*/) override { return false; }
};

// Anchor `tb` to the RTC at `tick` IF AND ONLY IF `rtc` returns a valid UTC.
// Returns true when it anchored (a real reading was available), false when the
// read failed — in which case the timebase is left untouched and keeps its
// current (honest "unknown", if nothing else has disciplined it) error bound.
// A valid anchor also only takes effect inside Timebase::onRtc() when nothing
// better (GNSS / beacon / holdover) is already locked; see Timebase::onRtc().
inline bool anchorFromRtc(hal::IRtc& rtc, Timebase& tb, std::uint64_t tick) {
  double utc = 0.0;
  if (!rtc.readUtc(utc)) return false;
  tb.onRtc(tick, utc);
  return true;
}

}  // namespace adis
