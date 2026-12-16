// Host unit tests for adis::anchorFromRtc / adis::NullRtc (core/time_anchor.h),
// the boot-time RTC-fallback plumbing for the disciplined Timebase (Rule 6,
// open question #12).
//
// The point under test is an honesty property: the timebase must only claim
// RTC-grade time quality (config::kRtcErrorS) when a REAL RTC reading was
// available. With no RTC (the DS3231 driver is not written yet — Rule 11) the
// timebase must keep its "unknown" error bound rather than anchoring to a
// fabricated absolute time. A regression to the old unconditional
// onRtc(tick, 0.0) would fail test_null_rtc_leaves_timebase_unknown.
#include <unity.h>

#include <cstdint>

#include "config.h"
#include "core/time_anchor.h"
#include "core/timebase.h"
#include "hal/rtc.h"

using namespace adis;
using State = adis::Timebase::State;

void setUp() {}
void tearDown() {}

namespace {

// A fake DS3231 that returns a fixed, valid UTC — stands in for the real driver
// so the "valid reading" branch can be exercised on the host.
class FakeValidRtc : public adis::hal::IRtc {
 public:
  explicit FakeValidRtc(double utc) : utc_(utc) {}
  bool begin() override { return true; }
  bool readUtc(double& utc) override {
    utc = utc_;
    ++reads_;
    return true;
  }
  int reads() const { return reads_; }

 private:
  double utc_;
  int reads_ = 0;
};

// "Unknown" means the Timebase has not been disciplined: its reported error is
// the sentinel 1e9 s, enormously larger than the RTC's ~1 s bound. Any value
// well above the RTC bound proves no RTC-grade claim is being made.
constexpr double kUnknownFloorS = 1.0e6;  // 1e6 s >> kRtcErrorS (~1 s)

}  // namespace

// A failed RTC read must NOT anchor the clock and must NOT replace the honest
// "unknown" error with the RTC bound. This is the regression guard for the
// fabricated-0.0 defect.
void test_null_rtc_leaves_timebase_unknown() {
  Timebase tb;
  // Precondition: a fresh timebase reports "unknown".
  TEST_ASSERT_TRUE(tb.estErrorS() > kUnknownFloorS);
  TEST_ASSERT_FALSE(tb.locked());

  NullRtc rtc;
  const bool anchored = anchorFromRtc(rtc, tb, /*tick=*/1'000'000u);

  TEST_ASSERT_FALSE(anchored);
  // Still "unknown" — crucially NOT config::kRtcErrorS.
  TEST_ASSERT_TRUE(tb.estErrorS() > kUnknownFloorS);
  TEST_ASSERT_FALSE(tb.locked());
  TEST_ASSERT_EQUAL(static_cast<int>(State::Unlocked),
                    static_cast<int>(tb.state()));
}

// A valid RTC read anchors absolute time and adopts exactly the RTC error bound
// (config::kRtcErrorS) — the honest claim when a real reading exists.
void test_valid_rtc_anchors_with_rtc_error() {
  Timebase tb;
  FakeValidRtc rtc(1'700'000'000.0);  // a real-ish UTC epoch (2023)
  const std::uint64_t tick = 2'000'000u;

  const bool anchored = anchorFromRtc(rtc, tb, tick);

  TEST_ASSERT_TRUE(anchored);
  TEST_ASSERT_EQUAL(1, rtc.reads());
  // The RTC is a fallback, not a lock.
  TEST_ASSERT_FALSE(tb.locked());
  TEST_ASSERT_EQUAL(static_cast<int>(State::Unlocked),
                    static_cast<int>(tb.state()));
  // Now claims the RTC-grade bound, and only that.
  TEST_ASSERT_DOUBLE_WITHIN(1.0e-9, config::kRtcErrorS, tb.estErrorS());
  // Absolute time reads back at the anchored UTC (fresh model: no guard).
  TEST_ASSERT_DOUBLE_WITHIN(1.0e-6, 1'700'000'000.0, tb.toUtc(tick));
}

// anchorFromRtc reads the RTC exactly once and reports whether it anchored; a
// null RTC is read once and reports false (no retry storm, no hidden state).
void test_anchor_reads_rtc_once() {
  Timebase tb;
  NullRtc rtc;
  TEST_ASSERT_FALSE(anchorFromRtc(rtc, tb, 5u));

  FakeValidRtc ok(1'700'000'001.0);
  TEST_ASSERT_TRUE(anchorFromRtc(ok, tb, 6u));
  TEST_ASSERT_EQUAL(1, ok.reads());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_null_rtc_leaves_timebase_unknown);
  RUN_TEST(test_valid_rtc_anchors_with_rtc_error);
  RUN_TEST(test_anchor_reads_rtc_once);
  return UNITY_END();
}
