// ADIS ADR firmware — core/timebase.h
//
// Disciplined UTC timebase (Rule 6). Maps the node's free-running monotonic
// clock (ticks, nominally 1 MHz) onto UTC-seconds-as-double with an affine model
//     utc = ref_utc + rate * (tick - ref_tick)
// whose offset and rate are fitted from discipline edges, so timestamps BETWEEN
// edges are interpolated, not just snapped.
//
// Discipline sources, in priority order (highest wins):
//   GNSS PPS  - a 1PPS edge timestamped in an ISR, paired with the UTC second
//               the receiver reports for that pulse. Fitted by sliding-window
//               least squares; outlier pulses are rejected.
//   Beacon    - a Sync Master sync packet carrying UTC, timestamped on receipt
//               and corrected by a fixed radio latency (config.h). Same fit.
//   DS3231    - the free-running RTC, used only when nothing better is locked
//               (absolute offset, nominal rate).
//
// State machine (logged whenever it changes, Rule 6):
//   UNLOCKED - no disciplined lock; time from the RTC if set, else raw monotonic.
//   BEACON   - beacon-disciplined.
//   GNSS     - PPS-disciplined (best).
//   HOLDOVER - was GNSS/BEACON, the source was lost; coasting on the last fit
//              with the reported error GROWING over time until re-lock or until
//              it drops back to UNLOCKED.
//
// Guarantees (exercised by the native tests):
//   - while locked, the interpolated timestamp tracks a drifting crystal to well
//     within the reported error;
//   - in holdover the reported error is a true upper bound on the real error;
//   - a single outlier pulse does not move the fit;
//   - toUtc() is monotonic non-decreasing in tick ACROSS source switches — time
//     never goes backwards.
//
// Pure/framework-free and host-testable: it takes ticks and UTC values as
// numbers; the clock hardware is hal::IMonotonicClock and the PPS/UART/radio
// plumbing lives in the drivers.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace adis {

class Timebase {
 public:
  enum class State : std::uint8_t {
    Unlocked = 0,
    Beacon = 1,
    Gnss = 2,
    Holdover = 3,
  };

  // Which estimator is currently feeding the fit (for internal bookkeeping and
  // the file header's time_source field).
  enum class Source : std::uint8_t { None = 0, Rtc = 1, Beacon = 2, Pps = 3 };

  // A logged state transition (Rule 6: record the source and estimated error).
  struct StateChange {
    State from = State::Unlocked;
    State to = State::Unlocked;
    double utc_s = 0.0;      // UTC at the transition
    double est_err_s = 0.0;  // reported error bound at the transition
    std::uint64_t tick = 0;  // monotonic tick at the transition
  };

  struct Config {
    double nominal_tps = 1.0e6;
    std::size_t window = 32;
    double pps_outlier_s = 1.5e-3;
    double beacon_outlier_s = 10.0e-3;
    double pps_floor_err_s = 1.0e-6;
    double beacon_floor_err_s = 500.0e-6;
    double rtc_error_s = 1.0;
    double beacon_latency_s = 2.0e-3;
    std::uint64_t pps_timeout_ticks = 2'500'000;
    std::uint64_t beacon_timeout_ticks = 5'000'000;
    std::uint64_t holdover_max_ticks = 1'800'000'000;
    double holdover_rate_unc_ppm = 0.2;
    double holdover_drift_ppm_per_s = 0.01;
  };

  // Default configuration drawn from config.h.
  static Config defaultConfig();

  explicit Timebase(const Config& cfg = defaultConfig());

  // --- discipline inputs (fed by drivers / ISRs) ---------------------------
  // A PPS edge captured at monotonic `tick`, marking the top of UTC second
  // `utc_second`.
  void onPpsEdge(std::uint64_t tick, double utc_second);
  // A Sync Master beacon received at `tick`, carrying `utc_sent` (the fixed
  // radio latency is added internally).
  void onBeacon(std::uint64_t tick, double utc_sent);
  // A DS3231 reading of `utc` taken at `tick` (fallback only).
  void onRtc(std::uint64_t tick, double utc);

  // Advance the state machine: detect source loss, enter/leave holdover, and
  // recompute the reported error (which grows during holdover). Call once per
  // main-loop iteration with the current clock tick.
  void service(std::uint64_t now_tick);

  // --- outputs -------------------------------------------------------------
  // toUtc() runs in the sampling ISR. It reads the affine model through one
  // atomic pointer load (see the Model note below), so it never observes a
  // half-updated model while the main loop / PPS ISR is disciplining the clock.
  double toUtc(std::uint64_t tick) const;  // monotonic non-decreasing in tick
  State state() const { return state_; }
  Source source() const { return source_; }
  double estErrorS() const { return est_err_s_; }
  bool locked() const { return state_ == State::Gnss || state_ == State::Beacon; }
  bool hasModel() const { return have_model_; }
  double rateSecPerTick() const { return currentRate(); }

  // Reader-safety instrumentation (host tests only). The model is published to
  // the ISR reader by swapping an atomic pointer between two buffers; these let
  // a test confirm that a reader holding the pre-update model id still reads the
  // OLD, self-consistent model after a new one is adopted (no torn read).
  struct ModelView {
    double ref_tick;
    double ref_utc;
    double rate;
  };
  ModelView activeModel() const {
    const Model* m = active_;
    return ModelView{m->ref_tick, m->ref_utc, m->rate};
  }
  const void* activeModelId() const { return static_cast<const void*>(active_); }
  ModelView modelById(const void* id) const {
    const Model* m = static_cast<const Model*>(id);
    return ModelView{m->ref_tick, m->ref_utc, m->rate};
  }

  // Drain pending state-change events (the firmware persists them, Rule 6).
  // Returns the number written to out[0..cap).
  std::size_t drainStateChanges(StateChange* out, std::size_t cap);

 private:
  static constexpr std::size_t kFitCapacity = 64;  // max LSQ window

  void addPair(std::uint64_t tick, double utc);     // push into the fit window
  void clearWindow();
  void recomputeFit();                              // LSQ -> rate + residuals
  bool isOutlier(std::uint64_t tick, double utc, double threshold) const;
  void adoptModel(std::uint64_t tick, double raw_utc, double new_rate);
  void setState(State s, std::uint64_t tick, double err);
  double lockedErr() const;                         // residual-based error

  Config cfg_;

  // Affine model, double-buffered for lock-free publication. toUtc() runs in the
  // sampling ISR; the discipline inputs (onPpsEdge from the PPS ISR, onBeacon /
  // onRtc from the main loop) are the single logical writer. adoptModel() fills
  // the INACTIVE buffer and publishes it with ONE atomic pointer store, so a
  // reader sees either the whole old model or the whole new one, never a torn
  // mix of the two. Mirrors the SPSC doctrine in core/ring_buffer.h: a naturally
  // aligned pointer store is atomic on the Cortex-M7, and atomic_signal_fence
  // orders the field writes before the pointer publish (and the publish before
  // the field reads on the consumer side).
  struct Model {
    double ref_tick = 0.0;
    double ref_utc = 0.0;
    double rate = 1.0e-6;  // seconds per tick
  };
  double currentRate() const { return active_->rate; }

  bool have_model_ = false;
  Model model_[2]{};
  Model* volatile active_ = &model_[0];  // published model (read by the ISR)
  double provisional_rate_ = 1.0e-6;     // LSQ slope staged by recomputeFit

  // Fit window (current disciplining source only).
  double win_t_[kFitCapacity] = {0};
  double win_u_[kFitCapacity] = {0};
  std::size_t win_count_ = 0;
  std::size_t win_head_ = 0;  // next write slot (ring)
  double fit_resid_max_ = 0.0;
  // Phase the monotonic guard knowingly carries AHEAD of the latest raw edge.
  // For PPS the raw edge is the exact UTC second, so this is the true phase
  // error at that edge and must be counted in the reported error bound.
  double offset_bias_ = 0.0;

  // Source / state bookkeeping.
  Source source_ = Source::None;
  State state_ = State::Unlocked;
  double est_err_s_ = 1.0e9;  // "unknown" until disciplined

  bool have_pps_ = false;
  bool have_beacon_ = false;
  std::uint64_t last_pps_tick_ = 0;
  std::uint64_t last_beacon_tick_ = 0;
  std::uint64_t last_fit_tick_ = 0;    // last accepted discipline edge
  double holdover_entry_err_ = 0.0;

  // State-change event queue.
  static constexpr std::size_t kEventCap = 16;
  StateChange events_[kEventCap] = {};
  std::size_t event_count_ = 0;
};

}  // namespace adis
