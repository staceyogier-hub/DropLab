// Host unit tests for core/ads1220.h — the framework-free ADS1220 helpers.
// Pins the datasheet-derived command encoders and register values (SBAS501D
// 8.6, as supplied) and exercises the 24-bit two's-complement decode and the
// data-format maths. The SPI glue in drivers/ads1220_load_adc.cpp is Teensy-only
// and compile-verified; this covers everything that is pure logic (Rule 9).
#include <unity.h>

#include <cstdint>

#include "board_pins.h"
#include "config.h"
#include "core/ads1220.h"

using namespace adis::ads1220;

void setUp() {}
void tearDown() {}

void test_command_encoders_match_datasheet() {
  // Stand-alone commands.
  TEST_ASSERT_EQUAL_HEX8(0x06, kCmdReset);
  TEST_ASSERT_EQUAL_HEX8(0x08, kCmdStartSync);
  TEST_ASSERT_EQUAL_HEX8(0x02, kCmdPowerdown);
  TEST_ASSERT_EQUAL_HEX8(0x10, kCmdRdata);

  // Write all four registers from reg 0: 0x43; read all four back: 0x23.
  TEST_ASSERT_EQUAL_HEX8(0x43, cmdWreg(0, 4));
  TEST_ASSERT_EQUAL_HEX8(0x23, cmdRreg(0, 4));
  // A single-register access (count 1) clears the nn field.
  TEST_ASSERT_EQUAL_HEX8(0x40, cmdWreg(0, 1));
  TEST_ASSERT_EQUAL_HEX8(0x20, cmdRreg(0, 1));
  // Start register is encoded in bits 3:2 (reg 2, count 1 -> 0x28).
  TEST_ASSERT_EQUAL_HEX8(0x28, cmdRreg(2, 1));
}

void test_register_values_match_our_configuration() {
  TEST_ASSERT_EQUAL_HEX8(0x0E, kReg0);  // MUX AIN0/AIN1, gain 128, PGA on
  TEST_ASSERT_EQUAL_HEX8(0xD4, kReg1);  // 2000 SPS turbo, continuous
  TEST_ASSERT_EQUAL_HEX8(0x40, kReg2);  // external VREF on REFP0/REFN0
  TEST_ASSERT_EQUAL_HEX8(0x00, kReg3);
  TEST_ASSERT_EQUAL_HEX8(0x0E, kConfig[0]);
  TEST_ASSERT_EQUAL_HEX8(0xD4, kConfig[1]);
  TEST_ASSERT_EQUAL_HEX8(0x40, kConfig[2]);
  TEST_ASSERT_EQUAL_HEX8(0x00, kConfig[3]);

  // Decode the bit-fields we rely on, so an accidental edit is caught.
  TEST_ASSERT_EQUAL_UINT8(0x0, (kReg0 >> 4) & 0x0F);  // MUX = AIN0/AIN1
  TEST_ASSERT_EQUAL_UINT8(0x7, (kReg0 >> 1) & 0x07);  // GAIN = 128
  TEST_ASSERT_EQUAL_UINT8(0x0, kReg0 & 0x01);         // PGA_BYPASS = 0
  TEST_ASSERT_EQUAL_UINT8(0x6, (kReg1 >> 5) & 0x07);  // DR = 2000 SPS (turbo)
  TEST_ASSERT_EQUAL_UINT8(0x2, (kReg1 >> 3) & 0x03);  // MODE = turbo
  TEST_ASSERT_EQUAL_UINT8(0x1, (kReg1 >> 2) & 0x01);  // CM = continuous
  TEST_ASSERT_EQUAL_UINT8(0x1, (kReg2 >> 6) & 0x03);  // VREF = external
  TEST_ASSERT_EQUAL_UINT8(0x0, (kReg2 >> 4) & 0x03);  // 50/60 = off at 2000 SPS
}

void test_raw_from_bytes_sign_extends() {
  TEST_ASSERT_EQUAL_INT32(0, rawFromBytes(0x00, 0x00, 0x00));
  TEST_ASSERT_EQUAL_INT32(1, rawFromBytes(0x00, 0x00, 0x01));
  TEST_ASSERT_EQUAL_INT32(0x7FFFFF, rawFromBytes(0x7F, 0xFF, 0xFF));   // +full
  TEST_ASSERT_EQUAL_INT32(-1, rawFromBytes(0xFF, 0xFF, 0xFF));         // -1
  TEST_ASSERT_EQUAL_INT32(-8388608, rawFromBytes(0x80, 0x00, 0x00));   // -full
  TEST_ASSERT_EQUAL_INT32(-256, rawFromBytes(0xFF, 0xFF, 0x00));
  TEST_ASSERT_EQUAL_INT32(kFullScale, 8388608);
}

void test_data_format_maths() {
  // Full-scale positive counts map to VREF/gain volts: (2*VREF/gain)/2^24 * 2^23.
  const double vref = 2.048, gain = 128.0;
  const double fs_volts = countsToVolts(kFullScale, vref, gain);
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, static_cast<float>(vref / gain),
                           static_cast<float>(fs_volts));  // 0.016 V
  // One LSB is positive and tiny; zero counts are zero volts.
  TEST_ASSERT_TRUE(voltsPerCount(vref, gain) > 0.0);
  TEST_ASSERT_FLOAT_WITHIN(1e-9f, 0.0f,
                           static_cast<float>(countsToVolts(0, vref, gain)));
  // Sign is preserved through the conversion.
  TEST_ASSERT_TRUE(countsToVolts(-100, vref, gain) < 0.0);
}

void test_default_build_leaves_clock_pin_undriven() {
  // Rev B default: every ADS1220 runs on its own internal oscillator (CLK tied to
  // ground, R26 = 0 Ohm), so NOTHING drives Teensy pin 33 (ADC_CLK_T). The driver
  // only touches pin 33 inside startExternalClock(), which begin() calls solely
  // `if (ext_clock_)`, and ext_clock_ defaults to config::kAds1220ExternalClock.
  // This native build is the default build (ADIS_ADS1220_SHARED_CLOCK undefined),
  // so the flag MUST be false here — proving the shipped firmware leaves pin 33
  // spare. (The opt-in flip is checked by tools/test_ads1220_clock.py.)
#if defined(ADIS_ADS1220_SHARED_CLOCK)
  TEST_FAIL_MESSAGE("native gate must build the DEFAULT clock config "
                    "(ADIS_ADS1220_SHARED_CLOCK must not be defined here)");
#endif
  TEST_ASSERT_FALSE(adis::config::kAds1220ExternalClock);
  // The clock pin is pin 33 (named so the gate is unambiguous about which pin
  // stays undriven by default).
  TEST_ASSERT_EQUAL_UINT8(33, adis::pins::kLoadAdcClkOut);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_command_encoders_match_datasheet);
  RUN_TEST(test_register_values_match_our_configuration);
  RUN_TEST(test_raw_from_bytes_sign_extends);
  RUN_TEST(test_data_format_maths);
  RUN_TEST(test_default_build_leaves_clock_pin_undriven);
  return UNITY_END();
}
