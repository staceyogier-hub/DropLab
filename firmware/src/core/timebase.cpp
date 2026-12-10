// ADIS ADR firmware — core/timebase.cpp
#include "core/timebase.h"

#include <atomic>
#include <cmath>

#include "config.h"

namespace adis {

Timebase::Config Timebase::defaultConfig() {
  Config c;
  c.nominal_tps = config::kNominalTicksPerSecond;
  c.window = config::kTimebaseWindow;
  c.pps_outlier_s = config::kPpsOutlierS;
  c.beacon_outlier_s = config::kBeaconOutlierS;
  c.pps_floor_err_s = config::kPpsFloorErrS;
  c.beacon_floor_err_s = config::kBeaconFloorErrS;
  c.rtc_error_s = config::kRtcErrorS;
  c.beacon_latency_s = config::kBeaconRadioLatencyS;
  c.pps_timeout_ticks = config::kPpsTimeoutTicks;
  c.beacon_timeout_ticks = config::kBeaconTimeoutTicks;
  c.holdover_max_ticks = config::kHoldoverMaxTicks;
  c.holdover_rate_unc_ppm = config::kHoldoverRateUncPpm;
  c.holdover_drift_ppm_per_s = config::kHoldoverDriftPpmPerS;
  return c;
}

Timebase::Timebase(const Config& cfg) : cfg_(cfg) {
  if (cfg_.window < 2) cfg_.window = 2;
  if (cfg_.window > kFitCapacity) cfg_.window = kFitCapacity;
  if (cfg_.nominal_tps <= 0.0) cfg_.nominal_tps = 1.0e6;
  const double r = 1.0 / cfg_.nominal_tps;
  model_[0].rate = r;
  model_[1].rate = r;
  active_ = &model_[0];
  provisional_rate_ = r;
}

// --- affine model ----------------------------------------------------------
double Timebase::toUtc(std::uint64_t tick) const {
  const Model* m = active_;                             // atomic pointer load
  std::atomic_signal_fence(std::memory_order_acquire);  // publish before fields
  return m->ref_utc + m->rate * (static_cast<double>(tick) - m->ref_tick);
}

void Timebase::adoptModel(std::uint64_t tick, double raw_utc, double new_rate) {
  // Monotonic guard: the new model must not read EARLIER at the switch tick than
  // the current one does, so switching source never moves time backwards.
  const double old_val = have_model_ ? toUtc(tick) : raw_utc;
  const double adj = old_val - raw_utc;
  const double guard = (adj > 0.0 ? adj : 0.0);
  // Fill the INACTIVE buffer, then publish it with one atomic pointer store, so
  // the sampling ISR reader never sees a half-written model (torn read).
  Model* next = (active_ == &model_[0]) ? &model_[1] : &model_[0];
  next->ref_tick = static_cast<double>(tick);
  next->ref_utc = raw_utc + guard;
  next->rate = new_rate;
  std::atomic_signal_fence(std::memory_order_release);  // fields before publish
  active_ = next;
  have_model_ = true;
  offset_bias_ = guard;  // known phase we are carrying ahead of the raw edge
}

// --- fit window ------------------------------------------------------------
void Timebase::clearWindow() {
  win_count_ = 0;
  win_head_ = 0;
  fit_resid_max_ = 0.0;
}

void Timebase::addPair(std::uint64_t tick, double utc) {
  win_t_[win_head_] = static_cast<double>(tick);
  win_u_[win_head_] = utc;
  win_head_ = (win_head_ + 1) % cfg_.window;
  if (win_count_ < cfg_.window) ++win_count_;
}

void Timebase::recomputeFit() {
  // Least-squares slope (seconds per tick) over the window, plus the maximum
  // residual (phase scatter) as the lock-error estimate. Two-pass about the
  // mean for numerical conditioning with large tick values.
  const std::size_t n = win_count_;
  if (n < 2) return;
  double mean_t = 0.0, mean_u = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    mean_t += win_t_[i];
    mean_u += win_u_[i];
  }
  mean_t /= static_cast<double>(n);
  mean_u /= static_cast<double>(n);
  double stt = 0.0, stu = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double dt = win_t_[i] - mean_t;
    stt += dt * dt;
    stu += dt * (win_u_[i] - mean_u);
  }
  const double b = stt > 0.0 ? stu / stt : 1.0 / cfg_.nominal_tps;
  const double a = mean_u - b * mean_t;  // line: u = a + b*t
  double resid = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double r = std::fabs(win_u_[i] - (a + b * win_t_[i]));
    if (r > resid) resid = r;
  }
  fit_resid_max_ = resid;
  provisional_rate_ = b;  // staged slope; adoptModel publishes it with the guard
}

bool Timebase::isOutlier(std::uint64_t tick, double utc, double threshold) const {
  return std::fabs(utc - toUtc(tick)) > threshold;
}

double Timebase::lockedErr() const {
  const double floor =
      (source_ == Source::Pps) ? cfg_.pps_floor_err_s : cfg_.beacon_floor_err_s;
  return fit_resid_max_ + offset_bias_ + floor;
}

// --- state transitions -----------------------------------------------------
void Timebase::setState(State to, std::uint64_t tick, double err) {
  const double utc = toUtc(tick);
  est_err_s_ = err;
  if (to != state_) {
    if (event_count_ < kEventCap) {
      events_[event_count_] = StateChange{state_, to, utc, err, tick};
      ++event_count_;
    }
    state_ = to;
  }
}

std::size_t Timebase::drainStateChanges(StateChange* out, std::size_t cap) {
  const std::size_t n = event_count_ < cap ? event_count_ : cap;
  for (std::size_t i = 0; i < n; ++i) out[i] = events_[i];
  // shift any remainder to the front
  for (std::size_t i = n; i < event_count_; ++i) events_[i - n] = events_[i];
  event_count_ -= n;
  return n;
}

// --- discipline inputs -----------------------------------------------------
void Timebase::onPpsEdge(std::uint64_t tick, double utc_second) {
  // Switch to PPS, or re-acquire after a gap (loss): start the fit fresh so a
  // stale pre-holdover window cannot corrupt the new lock.
  const bool reacquire =
      (source_ != Source::Pps) ||
      (have_pps_ && (tick - last_pps_tick_) > cfg_.pps_timeout_ticks);
  if (reacquire) {
    clearWindow();
    source_ = Source::Pps;
  }

  // Reject a single outlier once an established fit exists (never on the first
  // two pulses of a fresh lock).
  if (win_count_ >= 2 && isOutlier(tick, utc_second, cfg_.pps_outlier_s)) {
    return;  // fit and state unchanged
  }

  addPair(tick, utc_second);
  have_pps_ = true;
  last_pps_tick_ = tick;
  last_fit_tick_ = tick;

  if (win_count_ >= 2) {
    recomputeFit();
    adoptModel(tick, utc_second, provisional_rate_);  // anchor on the exact PPS second
    setState(State::Gnss, tick, lockedErr());
  } else {
    adoptModel(tick, utc_second, currentRate());  // provisional offset, keep last rate
  }
}

void Timebase::onBeacon(std::uint64_t tick, double utc_sent) {
  const double utc = utc_sent + cfg_.beacon_latency_s;

  // GNSS wins: if PPS is currently fresh, a beacon only refreshes its timer.
  const bool pps_fresh =
      have_pps_ && (tick - last_pps_tick_) <= cfg_.pps_timeout_ticks;
  if (state_ == State::Gnss && pps_fresh) {
    have_beacon_ = true;
    last_beacon_tick_ = tick;
    return;
  }

  const bool reacquire =
      (source_ != Source::Beacon) ||
      (have_beacon_ && (tick - last_beacon_tick_) > cfg_.beacon_timeout_ticks);
  if (reacquire) {
    clearWindow();
    source_ = Source::Beacon;
  }

  have_beacon_ = true;
  last_beacon_tick_ = tick;

  if (win_count_ >= 2 && isOutlier(tick, utc, cfg_.beacon_outlier_s)) {
    return;
  }

  addPair(tick, utc);
  last_fit_tick_ = tick;

  if (win_count_ >= 2) {
    recomputeFit();
    adoptModel(tick, utc, provisional_rate_);
    setState(State::Beacon, tick, lockedErr());
  } else {
    adoptModel(tick, utc, currentRate());
  }
}

void Timebase::onRtc(std::uint64_t tick, double utc) {
  // The RTC is fallback only: never downgrade a real lock or a holdover coast.
  if (state_ == State::Gnss || state_ == State::Beacon ||
      state_ == State::Holdover) {
    return;
  }
  source_ = Source::Rtc;
  adoptModel(tick, utc, currentRate());  // nominal rate; RTC is not rate-disciplined
  setState(State::Unlocked, tick, cfg_.rtc_error_s);
}

// --- state machine service -------------------------------------------------
void Timebase::service(std::uint64_t now_tick) {
  switch (state_) {
    case State::Gnss:
      if ((now_tick - last_pps_tick_) > cfg_.pps_timeout_ticks) {
        holdover_entry_err_ = lockedErr();
        double dt = (static_cast<double>(now_tick) -
                     static_cast<double>(last_fit_tick_)) * currentRate();
        if (dt < 0.0) dt = 0.0;
        const double err = holdover_entry_err_ +
                           (cfg_.holdover_rate_unc_ppm * 1e-6) * dt +
                           (cfg_.holdover_drift_ppm_per_s * 1e-6) * dt * dt;
        setState(State::Holdover, now_tick, err);
      } else {
        est_err_s_ = lockedErr();
      }
      break;

    case State::Beacon:
      if ((now_tick - last_beacon_tick_) > cfg_.beacon_timeout_ticks) {
        holdover_entry_err_ = lockedErr();
        double dt = (static_cast<double>(now_tick) -
                     static_cast<double>(last_fit_tick_)) * currentRate();
        if (dt < 0.0) dt = 0.0;
        const double err = holdover_entry_err_ +
                           (cfg_.holdover_rate_unc_ppm * 1e-6) * dt +
                           (cfg_.holdover_drift_ppm_per_s * 1e-6) * dt * dt;
        setState(State::Holdover, now_tick, err);
      } else {
        est_err_s_ = lockedErr();
      }
      break;

    case State::Holdover: {
      if ((now_tick - last_fit_tick_) > cfg_.holdover_max_ticks) {
        // Give up the coast and fall back to the (large-error) RTC estimate.
        const double err = have_model_ ? cfg_.rtc_error_s : 1.0e9;
        source_ = Source::Rtc;
        setState(State::Unlocked, now_tick, err);
      } else {
        double dt = (static_cast<double>(now_tick) -
                     static_cast<double>(last_fit_tick_)) * currentRate();
        if (dt < 0.0) dt = 0.0;
        est_err_s_ = holdover_entry_err_ +
                     (cfg_.holdover_rate_unc_ppm * 1e-6) * dt +
                     (cfg_.holdover_drift_ppm_per_s * 1e-6) * dt * dt;
      }
      break;
    }

    case State::Unlocked:
      est_err_s_ = (have_model_ && source_ == Source::Rtc) ? cfg_.rtc_error_s
                                                           : est_err_s_;
      break;
  }
}

}  // namespace adis
