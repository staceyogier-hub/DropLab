// Host unit tests for the per-channel measured-rate meter (core/channel_rate.h).
//
// Rev B (12 Dec 2026): the ADS1220 CLK pins are tied to ground, so each load-cell
// ADC runs on its own internal oscillator and fires its own DRDY — there is no
// shared clock and no "out of step" reference. Instead each channel's ACTUAL rate
// is measured from the spacing of its own edges and written to the file header.
// These tests pin that measurement: five channels at slightly different rates
// (independent oscillators, ~±2 %) each read back correctly.
#include <unity.h>

#include <cmath>
#include <cstdint>

#include "core/channel_rate.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// A channel fed at exactly 2000 Hz for one second reads back 2000 Hz.
void test_single_channel_rate_is_measured() {
  ChannelRateMeter m(5);
  const double period = 1.0 / 2000.0;
  for (int i = 0; i < 2000; ++i) m.sample(0, i * period);  // t = 0 .. 0.9995 s
  // 2000 samples span 1999 periods over (2000-1)*period s -> exactly 2000 Hz.
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 2000.0f, m.rateHz(0));
  TEST_ASSERT_EQUAL_UINT32(2000, m.count(0));
}

// Independent oscillators: each channel at its own rate, each measured on its own.
void test_each_channel_measured_independently() {
  ChannelRateMeter m(5);
  // Channel c runs at 2000/(1+0.004*c) Hz: 2000, ~1992, ~1984, ~1976, ~1968.
  const double base = 1.0 / 2000.0;
  const int n = 4000;
  for (int c = 0; c < 5; ++c) {
    const double period = base * (1.0 + 0.004 * c);
    for (int i = 0; i < n; ++i) m.sample(static_cast<std::uint8_t>(c), i * period);
  }
  for (int c = 0; c < 5; ++c) {
    const float expect = static_cast<float>(2000.0 / (1.0 + 0.004 * c));
    TEST_ASSERT_FLOAT_WITHIN(0.5f, expect, m.rateHz(static_cast<std::uint8_t>(c)));
  }
  // The channels really are distinct (not all clamped to one rate): channel 0 at
  // 2000 Hz vs channel 4 at ~1968.5 Hz is a ~31 Hz spread.
  TEST_ASSERT_TRUE(m.rateHz(0) - m.rateHz(4) > 25.0f);
}

// Fewer than two samples, or a zero span, is "not measurable" (0), never inf/nan.
void test_insufficient_samples_report_zero() {
  ChannelRateMeter m(5);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.rateHz(0));  // no samples
  m.sample(1, 10.0);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.rateHz(1));  // one sample
  m.sample(2, 5.0);
  m.sample(2, 5.0);                            // same timestamp -> zero span
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.rateHz(2));
}

// Out-of-order timestamps never make the span negative (rate stays finite, >=0).
void test_out_of_order_does_not_go_negative() {
  ChannelRateMeter m(5);
  m.sample(0, 1.000);
  m.sample(0, 1.001);
  m.sample(0, 0.500);  // stale/backward edge: must not shrink the span
  const float r = m.rateHz(0);
  TEST_ASSERT_TRUE(r >= 0.0f);
  TEST_ASSERT_TRUE(std::isfinite(r));
}

// reset() clears every channel.
void test_reset_clears() {
  ChannelRateMeter m(5);
  for (int i = 0; i < 100; ++i) m.sample(0, i * 0.001);
  TEST_ASSERT_TRUE(m.rateHz(0) > 0.0f);
  m.reset();
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.rateHz(0));
  TEST_ASSERT_EQUAL_UINT32(0, m.count(0));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_single_channel_rate_is_measured);
  RUN_TEST(test_each_channel_measured_independently);
  RUN_TEST(test_insufficient_samples_report_zero);
  RUN_TEST(test_out_of_order_does_not_go_negative);
  RUN_TEST(test_reset_clears);
  return UNITY_END();
}
