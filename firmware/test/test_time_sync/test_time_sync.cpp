// Host unit tests for adis::TimeSync (+ compiles against a HAL fake)
#include <unity.h>

#include "core/time_sync.h"
#include "sim/fake_sensors.h"  // exercises hal/ + fakes under native

using adis::TimeSync;
using Source = adis::TimeSync::Source;

void setUp() {}
void tearDown() {}

void test_invalid_on_construction() {
  TimeSync tb(1.0e6);
  TEST_ASSERT_FALSE(tb.valid());
  TEST_ASSERT_EQUAL(static_cast<int>(Source::None),
                    static_cast<int>(tb.source()));
}

void test_rtc_disciplines_then_pps_overrides() {
  TimeSync tb(1.0e6);
  TEST_ASSERT_TRUE(tb.discipline(1000000ull, 100.0, Source::Rtc, 1.0));
  TEST_ASSERT_TRUE(tb.valid());
  TEST_ASSERT_EQUAL(static_cast<int>(Source::Rtc),
                    static_cast<int>(tb.source()));

  TEST_ASSERT_TRUE(tb.discipline(2000000ull, 101.0, Source::Beacon, 0.01));
  TEST_ASSERT_EQUAL(static_cast<int>(Source::Beacon),
                    static_cast<int>(tb.source()));

  TEST_ASSERT_TRUE(tb.discipline(3000000ull, 102.0, Source::Pps, 1e-6));
  TEST_ASSERT_EQUAL(static_cast<int>(Source::Pps),
                    static_cast<int>(tb.source()));
}

void test_lower_priority_rejected_while_fresh() {
  TimeSync tb(1.0e6);
  tb.discipline(1000000ull, 100.0, Source::Pps, 1e-6);
  TEST_ASSERT_FALSE(tb.discipline(1000100ull, 100.0001, Source::Rtc, 1.0));
  TEST_ASSERT_EQUAL(static_cast<int>(Source::Pps),
                    static_cast<int>(tb.source()));
}

void test_pps_slope_estimation_and_interpolation() {
  TimeSync tb(1.0e6);
  // Two PPS edges 1 s of true time apart; oscillator ran a touch fast
  // (1,000,500 ticks for 1.0 s).
  tb.discipline(10'000'000ull, 500.0, Source::Pps, 1e-6);
  tb.discipline(11'000'500ull, 501.0, Source::Pps, 1e-6);

  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 1.0 / 1000500.0, tb.secPerTick());

  // Interpolate the exact half-second point between the two edges.
  const double mid = tb.toUtc(11'000'500ull - 500250ull);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 500.5, mid);
}

void test_stale_allows_lower_priority_takeover() {
  TimeSync tb(1.0e6);
  tb.setStaleWindowTicks(1'000'000);  // 1 s
  tb.discipline(1'000'000ull, 100.0, Source::Pps, 1e-6);
  TEST_ASSERT_TRUE(tb.discipline(5'000'000ull, 104.0, Source::Rtc, 1.0));
  TEST_ASSERT_EQUAL(static_cast<int>(Source::Rtc),
                    static_cast<int>(tb.source()));
}

void test_fake_clock_wiring() {
  adis::sim::FakeClock clk(1.0e6);
  clk.advance(2'500'000);
  TEST_ASSERT_EQUAL_UINT64(2'500'000ull, clk.ticks());
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0e6, clk.ticksPerSecond());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_invalid_on_construction);
  RUN_TEST(test_rtc_disciplines_then_pps_overrides);
  RUN_TEST(test_lower_priority_rejected_while_fresh);
  RUN_TEST(test_pps_slope_estimation_and_interpolation);
  RUN_TEST(test_stale_allows_lower_priority_takeover);
  RUN_TEST(test_fake_clock_wiring);
  return UNITY_END();
}
