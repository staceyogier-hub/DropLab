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

// The exact TENSION example from docs/calibration-file.md must parse to the
// documented values, fed through the same \r\n line split main.cpp's
// loadCalibrationFromSd() uses. This locks the documented grammar to the parser
// so the spec cannot silently drift from the code.
void test_documented_tension_example_parses() {
  // Verbatim from docs/calibration-file.md §7 (TENSION), incl. inline comments.
  char file[] =
      "# ADIS calibration - tension box, 5 sling legs\n"
      "node_id TENSION\n"
      "zero  0 1180      # SLING-L1\n"
      "scale 0 0.00045210\n"
      "zero  1 1205      # SLING-L2\n"
      "scale 1 0.00044980\n"
      "zero  2 1194      # SLING-L3\n"
      "scale 2 0.00045330\n"
      "zero  3 1211      # SLING-L4\n"
      "scale 3 0.00044870\n"
      "zero  4 1176      # SLING-APEX\n"
      "scale 4 0.00046010\n";

  CalibrationStore cal;
  cal.reset();
  for (char* line = std::strtok(file, "\r\n"); line;
       line = std::strtok(nullptr, "\r\n")) {
    cal.applyLine(line);
  }

  TEST_ASSERT_EQUAL_STRING("TENSION", cal.nodeId());  // box roll-call id, not a leg
  TEST_ASSERT_EQUAL_INT32(1180, cal.channel(0).zero_count);
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.00045210f, cal.channel(0).kN_per_count);
  TEST_ASSERT_EQUAL_INT32(1176, cal.channel(4).zero_count);
  TEST_ASSERT_FLOAT_WITHIN(1e-9, 0.00046010f, cal.channel(4).kN_per_count);
  // All five active channels have a non-zero scale -> the capture is calibrated.
  TEST_ASSERT_TRUE(cal.calibrated(5));
  // A trailing '#' comment on a value line does not corrupt the value.
  TEST_ASSERT_EQUAL_INT32(1205, cal.channel(1).zero_count);
}

// A STRUCT file carries only its identity; with no load channels it is not
// "calibrated" (active == 0), which is correct and must not read as calibrated.
void test_documented_struct_example_identity_only() {
  CalibrationStore cal;
  cal.reset();
  TEST_ASSERT_TRUE(cal.applyLine("# ADIS calibration"));
  TEST_ASSERT_TRUE(cal.applyLine("node_id PLT-FL"));
  TEST_ASSERT_EQUAL_STRING("PLT-FL", cal.nodeId());
  TEST_ASSERT_FALSE(cal.calibrated(0));  // no active channels -> not calibrated
}

// Documented in §4: a node_id longer than 16 chars is TRUNCATED to 16, and the
// line is still accepted (not rejected).
void test_node_id_truncated_to_sixteen_chars() {
  CalibrationStore cal;
  cal.reset();
  TEST_ASSERT_TRUE(cal.applyLine("node_id ABCDEFGHIJKLMNOPQRST"));  // 20 chars
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOP", cal.nodeId());       // first 16
  TEST_ASSERT_EQUAL_UINT(16u, std::strlen(cal.nodeId()));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_scaling_zero_full_and_negative_full_scale);
  RUN_TEST(test_uncalibrated_channel_blocks_calibrated_flag);
  RUN_TEST(test_apply_lines_and_reject_garbage);
  RUN_TEST(test_text_roundtrip);
  RUN_TEST(test_documented_tension_example_parses);
  RUN_TEST(test_documented_struct_example_identity_only);
  RUN_TEST(test_node_id_truncated_to_sixteen_chars);
  return UNITY_END();
}
