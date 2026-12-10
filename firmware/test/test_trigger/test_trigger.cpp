// Host unit tests for adis::TriggerEngine
#include <unity.h>

#include "core/triggers.h"

using adis::TriggerConfig;
using adis::TriggerEngine;
using adis::TriggerEvent;
using adis::TriggerSource;

void setUp() {}
void tearDown() {}

static TriggerConfig cfg() {
  TriggerConfig c;
  c.g_threshold = 3.0f;
  c.kn_threshold = 10.0f;
  c.radio_enabled = true;
  c.manual_enabled = true;
  return c;
}

void test_does_not_fire_when_disarmed() {
  TriggerEngine t(cfg());
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onResultantG(1.0, 50.0f, ev));  // huge g, but disarmed
  TEST_ASSERT_FALSE(t.fired());
}

void test_g_threshold_fires_once() {
  TriggerEngine t(cfg());
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onResultantG(1.0, 2.9f, ev));  // below threshold
  TEST_ASSERT_TRUE(t.onResultantG(1.1, 3.0f, ev));   // crosses
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::GThreshold),
                    static_cast<int>(ev.source));
  TEST_ASSERT_EQUAL_DOUBLE(1.1, ev.t_s);
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 3.0f, ev.value);
  // Single-shot per arm: a later crossing does not fire again.
  TEST_ASSERT_FALSE(t.onResultantG(1.2, 40.0f, ev));
  TEST_ASSERT_TRUE(t.fired());
}

void test_rearm_allows_refire() {
  TriggerEngine t(cfg());
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_TRUE(t.onResultantG(1.0, 5.0f, ev));
  t.arm();  // re-arm
  TEST_ASSERT_FALSE(t.fired());
  TEST_ASSERT_TRUE(t.onResultantG(2.0, 5.0f, ev));
}

void test_tension_threshold() {
  TriggerEngine t(cfg());
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onTensionKn(1.0, 9.9f, ev));
  TEST_ASSERT_TRUE(t.onTensionKn(1.5, 12.0f, ev));
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::KnThreshold),
                    static_cast<int>(ev.source));
}

void test_radio_and_manual() {
  TriggerEngine t(cfg());
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_TRUE(t.onRadio(7.0, ev));
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::Radio),
                    static_cast<int>(ev.source));

  t.arm();
  TEST_ASSERT_TRUE(t.onManual(8.0, ev));
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::Manual),
                    static_cast<int>(ev.source));
}

void test_disabled_threshold_never_fires() {
  TriggerConfig c = cfg();
  c.g_threshold = 0.0f;  // disabled
  TriggerEngine t(c);
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onResultantG(1.0, 100.0f, ev));
}

void test_debounce_needs_consecutive_samples() {
  TriggerConfig c = cfg();
  c.debounce_samples = 3;  // must stay over threshold for 3 samples
  TriggerEngine t(c);
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onResultantG(1.0, 5.0f, ev));  // run 1
  TEST_ASSERT_FALSE(t.onResultantG(1.1, 5.0f, ev));  // run 2
  TEST_ASSERT_TRUE(t.onResultantG(1.2, 5.0f, ev));   // run 3 -> fire
  TEST_ASSERT_EQUAL_DOUBLE(1.2, ev.t_s);             // fires on the confirming sample
}

void test_debounce_rejects_single_spike() {
  TriggerConfig c = cfg();
  c.debounce_samples = 2;  // a one-sample glitch must not fire
  TriggerEngine t(c);
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onResultantG(1.0, 50.0f, ev));  // spike, run 1
  TEST_ASSERT_FALSE(t.onResultantG(1.1, 0.5f, ev));   // drops below -> run reset
  TEST_ASSERT_FALSE(t.onResultantG(1.2, 50.0f, ev));  // run 1 again
  TEST_ASSERT_TRUE(t.onResultantG(1.3, 50.0f, ev));   // run 2 -> fire
  TEST_ASSERT_FALSE(t.fired() && ev.t_s != 1.3);      // fired at the sustained pair
}

void test_tension_debounce() {
  TriggerConfig c = cfg();
  c.debounce_samples = 2;
  TriggerEngine t(c);
  t.arm();
  TriggerEvent ev;
  TEST_ASSERT_FALSE(t.onTensionKn(1.0, 20.0f, ev));  // run 1
  TEST_ASSERT_TRUE(t.onTensionKn(1.1, 20.0f, ev));   // run 2 -> fire
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::KnThreshold),
                    static_cast<int>(ev.source));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_does_not_fire_when_disarmed);
  RUN_TEST(test_g_threshold_fires_once);
  RUN_TEST(test_rearm_allows_refire);
  RUN_TEST(test_tension_threshold);
  RUN_TEST(test_radio_and_manual);
  RUN_TEST(test_disabled_threshold_never_fires);
  RUN_TEST(test_debounce_needs_consecutive_samples);
  RUN_TEST(test_debounce_rejects_single_spike);
  RUN_TEST(test_tension_debounce);
  return UNITY_END();
}
