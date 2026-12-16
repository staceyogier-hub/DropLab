// Host unit tests for the sample scheduler (core/scheduler.h). On native the
// ManualSampleScheduler is stepped by the test, so the cadence is deterministic:
// the period is derived from the tick source's rate and each step() fires the
// sink exactly one period later (Rule 2 — cadence is time-driven, not loop()).
#include <unity.h>

#include <cstdint>
#include <vector>

#include "core/scheduler.h"
#include "sim/fake_sensors.h"

using adis::ISampleSink;
using adis::ManualSampleScheduler;
using adis::sim::FakeClock;

void setUp() {}
void tearDown() {}

// Records the ticks it is fired at.
class RecordingSink : public ISampleSink {
 public:
  void onSampleTick(std::uint64_t tick) override { ticks.push_back(tick); }
  std::vector<std::uint64_t> ticks;
};

void test_rejects_bad_args() {
  FakeClock clk(1.0e6);
  ManualSampleScheduler sched(clk);
  RecordingSink sink;
  TEST_ASSERT_FALSE(sched.start(0, &sink));      // zero rate
  TEST_ASSERT_FALSE(sched.start(2000, nullptr));  // no sink
  TEST_ASSERT_FALSE(sched.running());
}

void test_period_from_rate() {
  FakeClock clk(1.0e6);  // 1 MHz tick source
  ManualSampleScheduler sched(clk);
  RecordingSink sink;
  TEST_ASSERT_TRUE(sched.start(2000, &sink));  // 2000 Hz -> 500 ticks/period
  TEST_ASSERT_TRUE(sched.running());
  TEST_ASSERT_EQUAL_UINT64(500, sched.periodTicks());
}

void test_fires_at_even_cadence() {
  FakeClock clk(1.0e6);
  clk.set(1000);  // anchor the first sample at tick 1000
  ManualSampleScheduler sched(clk);
  RecordingSink sink;
  sched.start(2000, &sink);  // period 500

  sched.step(10);
  TEST_ASSERT_EQUAL_UINT32(10, sink.ticks.size());
  for (std::size_t i = 0; i < sink.ticks.size(); ++i) {
    TEST_ASSERT_EQUAL_UINT64(1000 + 500 * i, sink.ticks[i]);
  }
}

void test_stop_halts_firing() {
  FakeClock clk(1.0e6);
  ManualSampleScheduler sched(clk);
  RecordingSink sink;
  sched.start(1000, &sink);
  sched.step();
  sched.stop();
  TEST_ASSERT_FALSE(sched.running());
  sched.step();  // must not fire while stopped
  TEST_ASSERT_EQUAL_UINT32(1, sink.ticks.size());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_rejects_bad_args);
  RUN_TEST(test_period_from_rate);
  RUN_TEST(test_fires_at_even_cadence);
  RUN_TEST(test_stop_halts_firing);
  return UNITY_END();
}
