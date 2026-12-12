// Host unit tests for the multi-ADS1220 data-ready cross-check
// (core/channel_sync.h): five channels in step for a simulated hour, then pulling
// one out of step raises the fault and flags the rows.
#include <unity.h>

#include <cstdint>

#include "core/channel_sync.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// All five ready for a simulated hour (1 Hz check): always in step, never faulted.
void test_five_channels_in_step_for_an_hour() {
  ChannelSyncMonitor m(5);
  for (int s = 0; s < 3600; ++s) {
    const bool all = m.check(0x1F);  // bits 0..4 ready
    TEST_ASSERT_TRUE(all);
  }
  TEST_ASSERT_TRUE(m.inStep());
  TEST_ASSERT_FALSE(m.fault());
  TEST_ASSERT_FALSE(m.rowsFlagged());
  TEST_ASSERT_EQUAL_UINT32(3600, m.checks());
  TEST_ASSERT_EQUAL_UINT32(0, m.flaggedChecks());
}

// One channel drops out: rows are flagged immediately, and a fault latches once
// the miss streak passes the tolerance.
void test_one_channel_out_of_step_raises_fault_and_flags() {
  ChannelSyncMonitor m(5, /*miss_tolerance=*/1);
  for (int s = 0; s < 100; ++s) TEST_ASSERT_TRUE(m.check(0x1F));
  TEST_ASSERT_FALSE(m.rowsFlagged());

  // Channel 3 stops showing data-ready (mask 0x17 = 0b10111).
  TEST_ASSERT_FALSE(m.check(0x17));  // first miss
  TEST_ASSERT_TRUE(m.rowsFlagged());
  TEST_ASSERT_FALSE(m.fault());      // streak 1, within tolerance
  TEST_ASSERT_EQUAL_UINT8(1, m.missStreak(3));

  TEST_ASSERT_FALSE(m.check(0x17));  // second consecutive miss
  TEST_ASSERT_TRUE(m.fault());       // streak 2 > tolerance -> fault latched
  TEST_ASSERT_EQUAL_UINT8(2, m.missStreak(3));

  // Fault stays latched even after the channel recovers.
  TEST_ASSERT_TRUE(m.check(0x1F));
  TEST_ASSERT_TRUE(m.inStep());
  TEST_ASSERT_TRUE(m.fault());
  TEST_ASSERT_TRUE(m.rowsFlagged());  // latched fault keeps rows flagged
  TEST_ASSERT_EQUAL_UINT8(0, m.missStreak(3));

  m.reset();
  TEST_ASSERT_FALSE(m.fault());
  TEST_ASSERT_FALSE(m.rowsFlagged());
}

// Only channel 3's streak grows; healthy channels stay at zero.
void test_miss_streak_is_per_channel() {
  ChannelSyncMonitor m(5, /*miss_tolerance=*/3);
  for (int i = 0; i < 3; ++i) m.check(0x17);  // channel 3 missing thrice
  TEST_ASSERT_EQUAL_UINT8(3, m.missStreak(3));
  TEST_ASSERT_EQUAL_UINT8(0, m.missStreak(0));
  TEST_ASSERT_EQUAL_UINT8(0, m.missStreak(4));
  TEST_ASSERT_FALSE(m.fault());               // 3 == tolerance, not yet over
  m.check(0x17);                              // 4 > 3 -> fault
  TEST_ASSERT_TRUE(m.fault());
}

// A start-up check that is already out of step flags the rows from the first row.
void test_startup_out_of_step_flags_immediately() {
  ChannelSyncMonitor m(5);
  TEST_ASSERT_FALSE(m.check(0x1E));  // channel 0 itself missing at start-up
  TEST_ASSERT_TRUE(m.rowsFlagged());
  TEST_ASSERT_EQUAL_UINT32(1, m.flaggedChecks());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_five_channels_in_step_for_an_hour);
  RUN_TEST(test_one_channel_out_of_step_raises_fault_and_flags);
  RUN_TEST(test_miss_streak_is_per_channel);
  RUN_TEST(test_startup_out_of_step_flags_immediately);
  return UNITY_END();
}
