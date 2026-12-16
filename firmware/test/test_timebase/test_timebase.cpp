// Host unit tests for adis::Timebase (the disciplined UTC timebase, Rule 6).
//
// The simulated oscillator is 30 ppm fast and slowly drifting (frequency moves
// 0.003 ppm/s), well inside the configured holdover drift bound (0.01 ppm/s).
// Each test prints its measured worst-case so the figures can be reported.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/timebase.h"

using adis::Timebase;
using State = adis::Timebase::State;

void setUp() {}
void tearDown() {}

// --- simulated crystal ------------------------------------------------------
namespace {
constexpr double kUtc0 = 1'700'000'000.0;  // arbitrary UTC epoch (s)
constexpr double kPpm0 = 30.0;             // 30 ppm fast
constexpr double kDriftPpmPerS = 0.003;    // frequency drift (ppm per second)

// Monotonic tick (micros) the fast, drifting crystal shows after t real seconds:
//   ticks(t) = 1e6*t + ppm0*t + 0.5*drift*t^2   (integral of the rate)
std::uint64_t tickAt(double t) {
  const double ticks = 1.0e6 * t + kPpm0 * t + 0.5 * kDriftPpmPerS * t * t;
  return static_cast<std::uint64_t>(std::llround(ticks));
}
double trueUtc(double t) { return kUtc0 + t; }
}  // namespace

// --- 1. locked accuracy: < 100 us while GNSS-locked -------------------------
void test_locked_accuracy_under_100us() {
  Timebase tb;  // default config (from config.h)
  const int kSeconds = 180;
  double worst = 0.0;

  for (int k = 0; k <= kSeconds; ++k) {
    tb.onPpsEdge(tickAt(k), trueUtc(k));
    tb.service(tickAt(k));
    if (k >= 40 && k < kSeconds) {  // after warm-up, sample between pulses
      for (int f = 1; f < 10; ++f) {
        const double t = k + 0.1 * f;
        const double err = std::fabs(tb.toUtc(tickAt(t)) - trueUtc(t));
        if (err > worst) worst = err;
      }
    }
  }

  std::printf("[locked]   state=%d worst-case error = %.3f us\n",
              static_cast<int>(tb.state()), worst * 1e6);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Gnss), static_cast<int>(tb.state()));
  TEST_ASSERT_TRUE(worst < 100e-6);
}

// --- 2. holdover: reported error >= true error for 10 minutes ---------------
void test_holdover_bound_holds_10min() {
  Timebase tb;
  const int kLock = 120;
  for (int k = 0; k <= kLock; ++k) {
    tb.onPpsEdge(tickAt(k), trueUtc(k));
    tb.service(tickAt(k));
  }

  double worst_true = 0.0;
  double min_margin = 1e18;
  double reported_at_end = 0.0;
  bool bound_ok = true;

  for (int s = 1; s <= 600; ++s) {  // 10 minutes of holdover
    const double t = kLock + s;
    const std::uint64_t tk = tickAt(t);
    tb.service(tk);
    const double true_err = std::fabs(tb.toUtc(tk) - trueUtc(t));
    const double reported = tb.estErrorS();
    if (reported < true_err) bound_ok = false;
    if (true_err > worst_true) worst_true = true_err;
    const double margin = reported - true_err;
    if (margin < min_margin) min_margin = margin;
    reported_at_end = reported;
  }

  std::printf("[holdover] state=%d worst TRUE error @600s = %.1f us; "
              "reported @600s = %.1f us; min margin = %.1f us\n",
              static_cast<int>(tb.state()), worst_true * 1e6,
              reported_at_end * 1e6, min_margin * 1e6);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Holdover),
                    static_cast<int>(tb.state()));
  TEST_ASSERT_TRUE(bound_ok);        // reported >= true for all 600 s
  TEST_ASSERT_TRUE(min_margin >= 0.0);
}

// --- 3. a single bad pulse is rejected --------------------------------------
void test_single_bad_pulse_rejected() {
  Timebase tb;
  for (int k = 0; k <= 60; ++k) {
    tb.onPpsEdge(tickAt(k), trueUtc(k));
    tb.service(tickAt(k));
  }

  // Snapshot the model, then feed one corrupt pulse (UTC wrong by +10 ms).
  const std::uint64_t ref = tickAt(60);
  const double before = tb.toUtc(ref);
  const double bad_utc = trueUtc(61) + 0.010;
  const double rejected_residual = std::fabs(bad_utc - tb.toUtc(tickAt(61)));
  tb.onPpsEdge(tickAt(61), bad_utc);
  const double after = tb.toUtc(ref);

  // Rejected => the model (hence any timestamp) is byte-for-byte unchanged.
  TEST_ASSERT_EQUAL_DOUBLE(before, after);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Gnss), static_cast<int>(tb.state()));

  // Good pulses resume; accuracy is unaffected by the rejected pulse.
  double worst = 0.0;
  for (int k = 62; k <= 120; ++k) {
    tb.onPpsEdge(tickAt(k), trueUtc(k));
    tb.service(tickAt(k));
    for (int f = 1; f < 10; ++f) {
      const double t = k + 0.1 * f;
      if (t > 120) break;
      const double err = std::fabs(tb.toUtc(tickAt(t)) - trueUtc(t));
      if (err > worst) worst = err;
    }
  }

  std::printf("[outlier]  rejected a pulse %.2f ms off the fit; "
              "post-rejection worst-case error = %.3f us\n",
              rejected_residual * 1e3, worst * 1e6);
  TEST_ASSERT_TRUE(worst < 100e-6);
}

// --- 4. switching source never makes time go backwards ----------------------
void test_source_switch_is_monotonic() {
  Timebase tb;
  const double latency = Timebase::defaultConfig().beacon_latency_s;

  double last_out = -1e18;
  double worst_backstep = 0.0;  // most-negative step seen (want 0)

  // One increasing timeline across UNLOCKED(RTC) -> BEACON -> GNSS -> HOLDOVER
  // -> GNSS(relock). RTC is 50 ms AHEAD of truth, so adopting the accurate
  // sources would step backwards if not guarded.
  for (int i = 0; i <= 2400; ++i) {
    const double t = 0.1 * i;
    const std::uint64_t tk = tickAt(t);

    if (i % 10 == 0) {
      const int k = i / 10;
      if (k == 0) {
        tb.onRtc(tk, trueUtc(0) + 0.050);        // fallback, biased +50 ms
      } else if (k >= 3 && k <= 8) {
        tb.onBeacon(tk, trueUtc(k) - latency);    // beacon carries true UTC
      } else if (k >= 9 && k <= 40) {
        tb.onPpsEdge(tk, trueUtc(k));             // GNSS lock
      } else if (k >= 200 && k <= 229) {
        tb.onPpsEdge(tk, trueUtc(k));             // re-lock after holdover
      }
      // k in [41,199]: nothing fed -> holdover
    }

    tb.service(tk);
    const double u = tb.toUtc(tk);
    const double step = u - last_out;
    if (step < worst_backstep) worst_backstep = step;
    last_out = u;
  }

  std::printf("[monotonic] final state=%d worst backward step = %.3f us "
              "(>=0 means never backwards)\n",
              static_cast<int>(tb.state()), worst_backstep * 1e6);
  TEST_ASSERT_TRUE(worst_backstep >= 0.0);
}

// --- 5. state changes are emitted for logging (Rule 6) ----------------------
void test_state_changes_logged() {
  Timebase tb;
  const double latency = Timebase::defaultConfig().beacon_latency_s;

  tb.onRtc(tickAt(0), trueUtc(0));                 // -> Unlocked
  for (int k = 1; k <= 4; ++k) tb.onBeacon(tickAt(k), trueUtc(k) - latency);  // -> Beacon
  for (int k = 5; k <= 12; ++k) { tb.onPpsEdge(tickAt(k), trueUtc(k)); tb.service(tickAt(k)); }  // -> Gnss
  for (int s = 1; s <= 10; ++s) tb.service(tickAt(12 + s * 1.0));  // PPS lost -> Holdover

  Timebase::StateChange ev[16];
  const std::size_t n = tb.drainStateChanges(ev, 16);
  TEST_ASSERT_TRUE(n >= 3);  // at least Beacon, Gnss, Holdover transitions
  // Each event carries a finite, non-negative reported error and a plausible UTC.
  bool saw_gnss = false, saw_holdover = false;
  for (std::size_t i = 0; i < n; ++i) {
    TEST_ASSERT_TRUE(ev[i].est_err_s >= 0.0);
    TEST_ASSERT_TRUE(ev[i].utc_s > kUtc0 - 1.0);
    if (ev[i].to == State::Gnss) saw_gnss = true;
    if (ev[i].to == State::Holdover) saw_holdover = true;
  }
  TEST_ASSERT_TRUE(saw_gnss);
  TEST_ASSERT_TRUE(saw_holdover);
  // Draining again yields nothing (events consumed).
  TEST_ASSERT_EQUAL_UINT32(0, tb.drainStateChanges(ev, 16));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_locked_accuracy_under_100us);
  RUN_TEST(test_holdover_bound_holds_10min);
  RUN_TEST(test_single_bad_pulse_rejected);
  RUN_TEST(test_source_switch_is_monotonic);
  RUN_TEST(test_state_changes_logged);
  return UNITY_END();
}
