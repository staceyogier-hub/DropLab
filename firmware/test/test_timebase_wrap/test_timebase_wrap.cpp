// Host unit tests for surviving the Teensy micros() rollover (audit part 4).
//
// The free-running 32-bit microsecond counter wraps every 2^32 us (~71.58 min).
// core::TickExtender turns it into a monotonic 64-bit tick BEFORE anything
// downstream sees it, so timestamps, the PPS least-squares fit, the pre-trigger
// window and the holdover error bound never have to reason about the wrap.
//
// These tests (1) prove the extender is monotonic across a wrap while a naive
// 32-bit cast steps backwards at the same point — i.e. the extension is
// load-bearing, not decorative — and (2) run the real Timebase across the wrap
// with a 1 PPS source and a capture (PreTrigger) in progress, asserting time
// never goes backwards, the GNSS lock is kept, the pre-trigger history stays in
// ascending time order, and the holdover bound stays an upper bound afterwards.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/pretrigger.h"
#include "core/tick_extend.h"
#include "core/timebase.h"

using adis::PreTrigger;
using adis::TickExtender;
using adis::Timebase;
using State = adis::Timebase::State;

void setUp() {}
void tearDown() {}

namespace {
constexpr std::uint64_t k2p32 = 0x1'0000'0000ULL;   // 2^32 us (the wrap period)
constexpr double kUtc0 = 1'700'000'000.0;           // arbitrary UTC epoch (s)

// Begin a few seconds BELOW the 32-bit wrap so a short test straddles it.
std::uint32_t rawAt(std::uint32_t start, double sec) {
  const std::uint64_t t = static_cast<std::uint64_t>(start) +
                          static_cast<std::uint64_t>(std::llround(sec * 1.0e6));
  return static_cast<std::uint32_t>(t);  // wraps mod 2^32, exactly like micros()
}

struct Sample {
  double t_s = 0.0;
};
}  // namespace

// --- 1. the extender is monotonic across a wrap; a naive cast is not ---------
void test_extender_monotonic_where_naive_wraps() {
  TickExtender ext;
  const std::uint32_t start =
      static_cast<std::uint32_t>(k2p32 - 3ull * 1'000'000ull);  // ~3 s before wrap

  std::uint64_t prev = ext.update(start);
  std::uint32_t naive_prev = start;
  bool ext_monotonic = true;
  bool naive_went_backwards = false;
  std::uint64_t crossings = 0;

  // ~6 s in 50 ms steps: crosses the 2^32 boundary exactly once.
  for (std::uint64_t us = 50'000; us <= 6ull * 1'000'000ull; us += 50'000) {
    const std::uint32_t raw = rawAt(start, static_cast<double>(us) / 1.0e6);
    const std::uint64_t t = ext.update(raw);
    if (t <= prev) ext_monotonic = false;  // strictly increasing (time advanced)
    prev = t;
    if (raw < naive_prev) {  // the bare 32-bit value jumps backwards at the wrap
      naive_went_backwards = true;
      ++crossings;
    }
    naive_prev = raw;
  }

  std::printf("[wrap] naive 32-bit counter stepped backwards %llu time(s); "
              "extended 64-bit tick monotonic=%d\n",
              static_cast<unsigned long long>(crossings),
              static_cast<int>(ext_monotonic));

  // Without the extension the raw counter DOES go backwards at the wrap (the
  // defect). With it, the 64-bit tick never does.
  TEST_ASSERT_TRUE(naive_went_backwards);
  TEST_ASSERT_TRUE(ext_monotonic);
  // The extended value is exactly one wrap-period above the raw after crossing.
  TEST_ASSERT_TRUE(ext.value() >= k2p32);
}

// --- 2. the full timebase survives the wrap, PPS running + capture in flight -
void test_timebase_across_wrap_pps_and_capture() {
  Timebase tb;
  TickExtender ext;
  PreTrigger<Sample, 256> history;  // a capture in progress straddling the wrap

  // Start 8 s before the wrap; 30 one-second PPS pulses span it (~k=8).
  const std::uint32_t start =
      static_cast<std::uint32_t>(k2p32 - 8ull * 1'000'000ull);
  const int kPulses = 30;

  double last_out = -1e18;
  double worst_backstep = 0.0;   // most-negative step in reported UTC (want 0)
  double worst_err = 0.0;        // |toUtc - trueUtc| after warm-up
  double push_last = -1e18;
  bool push_ordered = true;      // samples pushed in ascending time
  bool locked_after_wrap = false;

  for (int k = 0; k <= kPulses; ++k) {
    const std::uint64_t tk = ext.update(rawAt(start, k));
    tb.onPpsEdge(tk, kUtc0 + k);
    tb.service(tk);

    for (int f = 1; f < 20 && k < kPulses; ++f) {  // 20 capture samples / second
      const double sec = k + 0.05 * f;
      const std::uint64_t t = ext.update(rawAt(start, sec));
      const double u = tb.toUtc(t);

      const double step = u - last_out;
      if (step < worst_backstep) worst_backstep = step;
      last_out = u;

      Sample s;
      s.t_s = u;
      history.push(s);
      if (u < push_last) push_ordered = false;
      push_last = u;

      if (k >= 15) {  // well past the wrap (~k=8)
        const double err = std::fabs(u - (kUtc0 + sec));
        if (err > worst_err) worst_err = err;
      }
    }
    if (k >= 15 && tb.state() == State::Gnss) locked_after_wrap = true;
  }

  // The retained pre-trigger window is still in ascending time order.
  double fe_last = -1e18;
  bool history_ordered = true;
  history.forEach([&](const Sample& s) {
    if (s.t_s < fe_last) history_ordered = false;
    fe_last = s.t_s;
  });

  std::printf("[wrap] across 2^32: worst backstep = %.3f us, worst err = %.3f us, "
              "state=%d, history_ordered=%d\n",
              worst_backstep * 1e6, worst_err * 1e6,
              static_cast<int>(tb.state()), static_cast<int>(history_ordered));

  TEST_ASSERT_TRUE(worst_backstep >= 0.0);  // time never went backwards
  TEST_ASSERT_TRUE(locked_after_wrap);      // GNSS lock kept across the wrap
  TEST_ASSERT_TRUE(push_ordered);
  TEST_ASSERT_TRUE(history_ordered);        // pre-trigger window ordered
  TEST_ASSERT_TRUE(worst_err < 100e-6);     // timestamps accurate across the wrap

  // Holdover after the wrap: drop PPS and confirm the reported error stays an
  // upper bound on the true error for 2 minutes (the bound maths uses the 64-bit
  // tick, so the wrap is a non-event for it).
  bool bound_ok = true;
  double min_margin = 1e18;
  for (int s = 1; s <= 120; ++s) {
    const double sec = kPulses + s;
    const std::uint64_t t = ext.update(rawAt(start, sec));
    tb.service(t);
    const double true_err = std::fabs(tb.toUtc(t) - (kUtc0 + sec));
    const double reported = tb.estErrorS();
    if (reported < true_err) bound_ok = false;
    const double margin = reported - true_err;
    if (margin < min_margin) min_margin = margin;
  }
  std::printf("[wrap] holdover after wrap: state=%d min margin = %.1f us\n",
              static_cast<int>(tb.state()), min_margin * 1e6);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Holdover),
                    static_cast<int>(tb.state()));
  TEST_ASSERT_TRUE(bound_ok);
  TEST_ASSERT_TRUE(min_margin >= 0.0);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_extender_monotonic_where_naive_wraps);
  RUN_TEST(test_timebase_across_wrap_pps_and_capture);
  return UNITY_END();
}
