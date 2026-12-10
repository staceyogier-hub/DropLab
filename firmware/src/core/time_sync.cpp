// ADIS ADR firmware — core/time_sync.cpp
#include "core/time_sync.h"

namespace adis {

bool TimeSync::discipline(std::uint64_t tick, double utc, Source src,
                          double est_err_s) {
  // Accept if at least as trustworthy as the current source, or if the current
  // source has gone stale.
  const bool better_or_equal = priority(src) >= priority(source_);
  if (!(better_or_equal || stale(tick))) {
    return false;
  }

  // If this fix is from the same source as the current anchor, the anchor is
  // the previous edge of that source: estimate the oscillator slope from the
  // two. (On a source change, keep the nominal slope until two edges of the
  // new source arrive.)
  const bool same_source = have_anchor_ && (src == source_);
  if (same_source && tick != anchor_tick_) {
    const double span_ticks =
        static_cast<double>(tick) - static_cast<double>(anchor_tick_);
    const double span_s = utc - anchor_utc_;
    if (span_ticks > 0.0 && span_s > 0.0) {
      const double slope = span_s / span_ticks;
      // Clamp to +/- 20% of nominal so a wild edge cannot corrupt the timebase.
      const double nominal = 1.0 / nominal_tps_;
      if (slope >= nominal * 0.8 && slope <= nominal * 1.2) {
        sec_per_tick_ = slope;
      }
    }
  }

  anchor_tick_ = tick;
  anchor_utc_ = utc;
  have_anchor_ = true;
  source_ = src;
  est_err_s_ = est_err_s;
  last_update_tick_ = tick;
  return true;
}

double TimeSync::toUtc(std::uint64_t tick) const {
  if (!have_anchor_) {
    // Undisciplined: monotonic estimate from zero at nominal rate.
    return static_cast<double>(tick) * sec_per_tick_;
  }
  const double delta_ticks =
      static_cast<double>(tick) - static_cast<double>(anchor_tick_);
  return anchor_utc_ + delta_ticks * sec_per_tick_;
}

}  // namespace adis
