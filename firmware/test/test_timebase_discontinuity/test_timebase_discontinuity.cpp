// Host unit tests for time-continuity across source changes (audit part 5) and
// for the lock-free publication of the affine model (the torn-read fix).
//
// Part 5 — "time never goes backwards and never jumps silently". The firmware
// does NOT slew: when the disciplining source changes (GNSS -> holdover ->
// beacon -> re-lock) it REPLACES the affine model, but
//   (a) a monotonic guard in adoptModel() forbids the switch from ever reading
//       earlier than the current model, so toUtc() never steps backwards; and
//   (b) every source/state change emits a StateChange the firmware writes as a
//       time-state (discontinuity) record (main.cpp logTimeStateChanges), so a
//       forward correction is always marked in the file, never applied silently.
// This test asserts BOTH on one GNSS -> holdover -> beacon -> re-lock timeline.
//
// Torn-read fix — the model is read by the sampling ISR via toUtc() while the
// main loop / PPS ISR writes it. It is published by an atomic pointer swap
// between two buffers; this test confirms a reader holding the pre-update model
// id still sees the OLD, self-consistent model after a new one is adopted.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/timebase.h"

using adis::Timebase;
using State = adis::Timebase::State;

void setUp() {}
void tearDown() {}

namespace {
constexpr double kUtc0 = 1'700'000'000.0;
constexpr double kPpm0 = 30.0;           // 30 ppm fast crystal
constexpr double kDriftPpmPerS = 0.003;  // slow frequency drift

std::uint64_t tickAt(double t) {
  const double ticks = 1.0e6 * t + kPpm0 * t + 0.5 * kDriftPpmPerS * t * t;
  return static_cast<std::uint64_t>(std::llround(ticks));
}
double trueUtc(double t) { return kUtc0 + t; }
}  // namespace

// --- part 5: monotonic across a source change + the change is recorded -------
void test_no_backstep_and_change_is_recorded() {
  Timebase tb;
  const double latency = Timebase::defaultConfig().beacon_latency_s;

  double last_out = -1e18;
  double worst_backstep = 0.0;   // most-negative step in reported UTC (want >= 0)
  double max_step = 0.0;         // biggest inter-sample step (normal ~0.1 s)

  // GNSS lock -> PPS lost (holdover) -> beacon takes over -> GNSS re-locks.
  // The RTC seed is 40 ms AHEAD of truth, so adopting the accurate sources would
  // step BACKWARDS if the monotonic guard were not doing its job.
  for (int i = 0; i <= 1400; ++i) {
    const double t = 0.1 * i;
    const std::uint64_t tk = tickAt(t);

    if (i % 10 == 0) {
      const int k = i / 10;
      if (k == 0) {
        tb.onRtc(tk, trueUtc(0) + 0.040);      // biased fallback
      } else if (k >= 1 && k <= 20) {
        tb.onPpsEdge(tk, trueUtc(k));          // GNSS lock
      } else if (k >= 60 && k <= 90) {
        tb.onBeacon(tk, trueUtc(k) - latency);  // beacon takes over after holdover
      } else if (k >= 110 && k <= 140) {
        tb.onPpsEdge(tk, trueUtc(k));          // GNSS re-lock
      }
      // k in [21,59]: nothing fed -> holdover
    }

    tb.service(tk);
    const double u = tb.toUtc(tk);
    const double step = u - last_out;
    if (step < worst_backstep) worst_backstep = step;
    if (i > 0 && step > max_step) max_step = step;
    last_out = u;
  }

  // Collect the discontinuity records the firmware would write to the file.
  Timebase::StateChange ev[16];
  const std::size_t n = tb.drainStateChanges(ev, 16);
  bool saw_gnss = false, saw_holdover = false, saw_resource_after_holdover = false;
  for (std::size_t i = 0; i < n; ++i) {
    TEST_ASSERT_TRUE(ev[i].est_err_s >= 0.0);     // every record carries a bound
    TEST_ASSERT_TRUE(ev[i].utc_s > kUtc0 - 1.0);
    if (ev[i].to == State::Gnss) saw_gnss = true;
    if (ev[i].to == State::Holdover) saw_holdover = true;
    if (ev[i].from == State::Holdover) saw_resource_after_holdover = true;
  }

  std::printf("[part5] worst backstep = %.3f us (>=0 = never backwards); max "
              "inter-sample step = %.1f us; discontinuity records = %zu\n",
              worst_backstep * 1e6, max_step * 1e6, n);

  // (a) time never goes backwards across any source change
  TEST_ASSERT_TRUE(worst_backstep >= 0.0);
  // (b) the changes are RECORDED (not silent): GNSS, holdover, and a re-source
  //     out of holdover each produced a discontinuity record.
  TEST_ASSERT_TRUE(n >= 3);
  TEST_ASSERT_TRUE(saw_gnss);
  TEST_ASSERT_TRUE(saw_holdover);
  TEST_ASSERT_TRUE(saw_resource_after_holdover);
  // draining again yields nothing (records are consumed once written)
  TEST_ASSERT_EQUAL_UINT32(0, tb.drainStateChanges(ev, 16));
}

// --- torn-read fix: the model is published atomically (double-buffered) ------
void test_model_publish_is_atomic() {
  Timebase tb;

  // Establish model A (two PPS pulses => a real fit + lock).
  tb.onPpsEdge(tickAt(1), trueUtc(1));
  tb.onPpsEdge(tickAt(2), trueUtc(2));
  const void* idA = tb.activeModelId();
  const Timebase::ModelView A = tb.modelById(idA);

  // A reader (the sampling ISR) would latch idA and read fields through it. Now
  // the writer adopts a new model.
  tb.onPpsEdge(tickAt(3), trueUtc(3));
  const void* idB = tb.activeModelId();
  const Timebase::ModelView B = tb.modelById(idB);
  const Timebase::ModelView stillA = tb.modelById(idA);

  std::printf("[torn] idA=%p idB=%p  A.ref_utc=%.9f stillA.ref_utc=%.9f "
              "B.ref_utc=%.9f\n",
              idA, idB, A.ref_utc, stillA.ref_utc, B.ref_utc);

  // Published pointer moved to the OTHER buffer -> a reader never races the write.
  TEST_ASSERT_TRUE(idA != idB);
  // The buffer the reader still holds is byte-for-byte unchanged (no torn read).
  TEST_ASSERT_EQUAL_DOUBLE(A.ref_tick, stillA.ref_tick);
  TEST_ASSERT_EQUAL_DOUBLE(A.ref_utc, stillA.ref_utc);
  TEST_ASSERT_EQUAL_DOUBLE(A.rate, stillA.rate);
  // The update really happened (the new model differs from the old).
  const bool changed = (B.ref_tick != A.ref_tick) || (B.ref_utc != A.ref_utc) ||
                       (B.rate != A.rate);
  TEST_ASSERT_TRUE(changed);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_no_backstep_and_change_is_recorded);
  RUN_TEST(test_model_publish_is_atomic);
  return UNITY_END();
}
