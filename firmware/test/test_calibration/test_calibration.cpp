// Host unit tests for the calibration store (core/calibration.h): the
// counts->kN scaling at zero / full scale / negative full scale, and the SD
// text-format round-trip keyed by node id (Rule 8).
#include <unity.h>

#include <cstring>

#include "core/calibration.h"

using namespace adis;

void setUp() {}
void tearDown() {}

void test_scaling_zero_full_and_negative_full_scale() {
  CalibrationStore cal;
  cal.reset();
  const std::int32_t zero = 1200;         // raw count at zero load
  const float scale = 0.00045210f;        // kN per count
  const std::int32_t full = 8'000'000;    // ~full-scale swing of a 24-bit ADC
  cal.setZeroCount(0, zero);
  cal.setScale(0, scale);

  // At the zero count -> exactly 0 kN.
  TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.0f, cal.toKn(0, zero));
  // Positive full scale.
  TEST_ASSERT_FLOAT_WITHIN(1e-2, static_cast<float>(full) * scale,
                           cal.toKn(0, zero + full));
  // Negative full scale is the exact negative.
  TEST_ASSERT_FLOAT_WITHIN(1e-2, -static_cast<float>(full) * scale,
                           cal.toKn(0, zero - full));
}

void test_uncalibrated_channel_blocks_calibrated_flag() {
  CalibrationStore cal;
  cal.reset();
  cal.setScale(0, 0.0004f);
  cal.setScale(1, 0.0004f);
  // channel 2 has no scale yet
  TEST_ASSERT_TRUE(cal.calibrated(2));   // first two channels OK
  TEST_ASSERT_FALSE(cal.calibrated(3));  // channel 2 not calibrated
}

void test_apply_lines_and_reject_garbage() {
  CalibrationStore cal;
  cal.reset();
  TEST_ASSERT_TRUE(cal.applyLine("# a comment"));
  TEST_ASSERT_TRUE(cal.applyLine("   "));
  TEST_ASSERT_TRUE(cal.applyLine("node_id SLING-APEX"));
  TEST_ASSERT_TRUE(cal.applyLine("zero 2 -345"));
  TEST_ASSERT_TRUE(cal.applyLine("scale 2 0.0005"));
  TEST_ASSERT_EQUAL_STRING("SLING-APEX", cal.nodeId());
  TEST_ASSERT_EQUAL_INT32(-345, cal.channel(2).zero_count);
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.0005f, cal.channel(2).kN_per_count);

  // Malformed / out-of-range settings are rejected.
  TEST_ASSERT_FALSE(cal.applyLine("zero"));        // missing args
  TEST_ASSERT_FALSE(cal.applyLine("scale 9 0.1"));  // channel out of range
  TEST_ASSERT_FALSE(cal.applyLine("frobnicate 1")); // unknown keyword
}

void test_text_roundtrip() {
  CalibrationStore a;
  a.reset();
  a.setNodeId("SLING-L3");
  a.setZeroCount(0, 128);
  a.setScale(0, 0.00044980f);
  a.setZeroCount(1, -17);
  a.setScale(1, 0.00045990f);

  char buf[512];
  const std::size_t n = a.serialise(buf, sizeof buf);
  TEST_ASSERT_GREATER_THAN_UINT(0, n);

  // Re-parse line by line into a second store.
  CalibrationStore b;
  b.reset();
  for (char* line = std::strtok(buf, "\n"); line;
       line = std::strtok(nullptr, "\n")) {
    TEST_ASSERT_TRUE(b.applyLine(line));
  }
  TEST_ASSERT_EQUAL_STRING("SLING-L3", b.nodeId());
  TEST_ASSERT_EQUAL_INT32(128, b.channel(0).zero_count);
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.00044980f, b.channel(0).kN_per_count);
  TEST_ASSERT_EQUAL_INT32(-17, b.channel(1).zero_count);
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.00045990f, b.channel(1).kN_per_count);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_scaling_zero_full_and_negative_full_scale);
  RUN_TEST(test_uncalibrated_channel_blocks_calibrated_flag);
  RUN_TEST(test_apply_lines_and_reject_garbage);
  RUN_TEST(test_text_roundtrip);
  return UNITY_END();
}
