// Host unit tests for the node capture state machine (core/node_state.h).
// Exercises every state transition, the pre/post-trigger window lengths, the
// debounce, a tension spike on a single channel triggering a TENSION node, the
// low-battery clean stop, and the watchdog-restart re-arm onto a fresh file.
#include <unity.h>

#include "config.h"
#include "core/node_state.h"
#include "core/sample_stats.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// A controller that has booted and is ready to arm (sensors + card healthy).
static NodeController ready(const NodeConfig& cfg) {
  NodeController c(cfg);
  c.setSensorsHealthy(true);
  c.setCardReady(true);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Config),
                    static_cast<int>(c.state()));
  c.configComplete(false);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  return c;
}

static NodeConfig gcfg() {
  NodeConfig c = NodeConfig::defaultConfig();
  c.g_threshold = 3.0f;
  c.kn_threshold = 5.0f;  // enable the tension trigger for the tests
  c.debounce_ms = 50;
  c.post_trigger_s = 10.0f;
  return c;
}

void test_boot_config_to_idle() {
  NodeController c(gcfg());
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Config),
                    static_cast<int>(c.state()));
  c.setSensorsHealthy(true);
  c.setCardReady(true);
  NodeOutcome o = c.configComplete(false);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  TEST_ASSERT_FALSE(o.open_file);
}

void test_arm_refused_when_sensor_missing() {
  NodeController c(gcfg());
  c.setSensorsHealthy(false);  // a required sensor is absent
  c.setCardReady(true);
  c.configComplete(false);
  NodeOutcome o = c.arm();
  TEST_ASSERT_EQUAL(static_cast<int>(ArmRefusal::SensorMissing),
                    static_cast<int>(o.refusal));
  TEST_ASSERT_FALSE(o.open_file);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
}

void test_arm_refused_card_and_battery() {
  {
    NodeController c(gcfg());
    c.setSensorsHealthy(true);
    c.setCardReady(false);
    c.configComplete(false);
    TEST_ASSERT_EQUAL(static_cast<int>(ArmRefusal::CardNotReady),
                      static_cast<int>(c.arm().refusal));
  }
  {
    NodeController c(gcfg());
    c.setSensorsHealthy(true);
    c.setCardReady(true);
    c.setBatteryLow(true);
    c.configComplete(false);
    TEST_ASSERT_EQUAL(static_cast<int>(ArmRefusal::LowBattery),
                      static_cast<int>(c.arm().refusal));
  }
}

void test_arm_opens_fresh_indexed_file() {
  NodeController c = ready(gcfg());
  NodeOutcome o = c.arm();
  TEST_ASSERT_TRUE(o.open_file);
  TEST_ASSERT_EQUAL_UINT32(0, o.file_index);
  TEST_ASSERT_TRUE(o.persist_armed_changed && o.persist_armed_value);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Armed),
                    static_cast<int>(c.state()));
  // Disarm (no trigger) closes and clears the re-arm flag, back to idle.
  NodeOutcome d = c.disarm();
  TEST_ASSERT_TRUE(d.close_file);
  TEST_ASSERT_TRUE(d.persist_armed_changed && !d.persist_armed_value);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  // A second arm hands out the next index.
  TEST_ASSERT_EQUAL_UINT32(1, c.arm().file_index);
}

void test_g_trigger_fires_on_first_sample_flush_and_log() {
  NodeController c = ready(gcfg());
  c.arm();
  // A sub-threshold sample does not fire and stays ARMED (history rolling).
  const float lo[3] = {2.0f, 0.0f, 0.0f};  // resultant 2 g, under 3 g
  NodeOutcome o0 = c.onSample(99.9, resultantG(lo), true, 0.0f, false);
  TEST_ASSERT_FALSE(o0.write_trigger);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Armed),
                    static_cast<int>(c.state()));
  // Reference time-based debounce: the FIRST over-threshold sample fires,
  // flushes the pre-trigger history and goes LOGGING (no 2-sample wait).
  const float hi[3] = {5.0f, 0.0f, 0.0f};  // resultant 5 g, over 3 g threshold
  NodeOutcome o1 = c.onSample(100.0, resultantG(hi), true, 0.0f, false);
  TEST_ASSERT_TRUE(o1.flush_pretrigger);
  TEST_ASSERT_TRUE(o1.write_trigger);
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::GThreshold),
                    static_cast<int>(o1.trigger.source));
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
}

void test_post_trigger_window_length() {
  NodeConfig cfg = gcfg();
  cfg.post_trigger_s = 10.0f;
  NodeController c = ready(cfg);
  c.arm();
  const float hi[3] = {5.0f, 0.0f, 0.0f};
  const float g = resultantG(hi);
  c.onSample(1000.0, g, true, 0.0f, false);  // fires on this first sample
  const double t_trig = 1000.0;
  // Still logging just before the window closes.
  c.onTime(t_trig + 9.999);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
  // At/after the window it moves to POST.
  c.onTime(t_trig + 10.0);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Post),
                    static_cast<int>(c.state()));
  NodeOutcome o = c.postDrained();
  TEST_ASSERT_TRUE(o.close_file);
  TEST_ASSERT_TRUE(o.persist_armed_changed && !o.persist_armed_value);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
}

void test_pretrigger_window_length_matches_config() {
  // The pre-trigger history holds exactly rate x PRETRIGGER_S samples (Rule 7).
  const std::uint32_t expect =
      static_cast<std::uint32_t>(static_cast<float>(config::kSampleRateHz) *
                                 config::kPretriggerSeconds);
  TEST_ASSERT_EQUAL_UINT32(expect, config::kPretriggerCapacity);
}

void test_tension_spike_on_channel3_triggers() {
  // TENSION node: only channel 3 spikes; the others read zero. The max across
  // channels must still cross the threshold and fire the node.
  NodeController c = ready(gcfg());  // kn_threshold 5 kN, 50 ms debounce
  c.arm();
  float kN[5] = {0.0f, 0.0f, 0.0f, 9.9f, 0.0f};
  std::uint8_t which = 0;
  const float mx = maxTensionKn(kN, 5, which);
  TEST_ASSERT_EQUAL_UINT8(3, which);
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 9.9f, mx);
  // Fire-on-first (reference): a single over-threshold tension sample fires.
  NodeOutcome o1 = c.onSample(5.0, 0.0f, false, mx, true);
  TEST_ASSERT_TRUE(o1.write_trigger);
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::KnThreshold),
                    static_cast<int>(o1.trigger.source));
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
}

void test_radio_trigger_only_when_armed() {
  NodeController c = ready(gcfg());
  // Idle: a radio trigger is ignored.
  NodeOutcome i = c.onRadioTrigger(1.0);
  TEST_ASSERT_FALSE(i.write_trigger);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  c.arm();
  NodeOutcome a = c.onRadioTrigger(2.0);
  TEST_ASSERT_TRUE(a.write_trigger);
  TEST_ASSERT_EQUAL(static_cast<int>(TriggerSource::Radio),
                    static_cast<int>(a.trigger.source));
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
}

void test_manual_mark_triggers_then_annotates() {
  NodeController c = ready(gcfg());
  c.arm();
  NodeOutcome t = c.onManualMark(3.0);  // armed: manual trigger starts capture
  TEST_ASSERT_TRUE(t.write_trigger && t.flush_pretrigger);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
  NodeOutcome m = c.onManualMark(3.5);  // logging: annotate without leaving state
  TEST_ASSERT_TRUE(m.write_trigger);
  TEST_ASSERT_FALSE(m.flush_pretrigger);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));
}

void test_low_battery_clean_stop_while_logging() {
  NodeController c = ready(gcfg());
  c.arm();
  c.onManualMark(1.0);  // -> Logging
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::Logging),
                    static_cast<int>(c.led()));
  c.setBatteryLow(true);  // battery sags mid-capture
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::LowBattery),
                    static_cast<int>(c.led()));
  c.disarm();  // main.cpp calls disarm on low battery -> drain tail in POST
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Post),
                    static_cast<int>(c.state()));
  NodeOutcome done = c.postDrained();
  TEST_ASSERT_TRUE(done.close_file);  // the file is closed cleanly
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  // While low, arming is refused.
  TEST_ASSERT_EQUAL(static_cast<int>(ArmRefusal::LowBattery),
                    static_cast<int>(c.arm().refusal));
}

void test_watchdog_restart_rearms_on_fresh_file() {
  // Session 1: arm (file 0), a trigger, then the "reset" (we stop touching c1).
  NodeController c1 = ready(gcfg());
  NodeOutcome a1 = c1.arm();
  TEST_ASSERT_EQUAL_UINT32(0, a1.file_index);
  c1.onManualMark(1.0);  // Logging; persisted-armed flag is true
  const std::uint32_t next = c1.nextFileIndex();  // main.cpp persists this to EEPROM
  TEST_ASSERT_EQUAL_UINT32(1, next);

  // Session 2: a fresh controller after the watchdog reset. main.cpp restored
  // the persisted next index and the "we were armed" flag.
  NodeController c2(gcfg());
  c2.setSensorsHealthy(true);
  c2.setCardReady(true);
  c2.seedFileIndex(next);
  NodeOutcome boot = c2.configComplete(/*rearm_requested=*/true);
  TEST_ASSERT_TRUE(boot.open_file);
  TEST_ASSERT_EQUAL_UINT32(1, boot.file_index);  // a NEW file, not file 0
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Armed),
                    static_cast<int>(c2.state()));
}

void test_rearm_not_armable_clears_flag() {
  NodeController c(gcfg());
  c.setSensorsHealthy(true);
  c.setCardReady(true);
  c.setBatteryLow(true);  // cannot re-arm now
  NodeOutcome boot = c.configComplete(/*rearm_requested=*/true);
  TEST_ASSERT_FALSE(boot.open_file);
  TEST_ASSERT_TRUE(boot.persist_armed_changed && !boot.persist_armed_value);
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
}

void test_offload_transitions() {
  NodeController c = ready(gcfg());
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Offload),
                    static_cast<int>((c.offloadStart(), c.state())));
  c.offloadDone();
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                    static_cast<int>(c.state()));
  // Offload is refused mid-capture.
  c.arm();
  c.onManualMark(1.0);  // Logging
  TEST_ASSERT_EQUAL(static_cast<int>(ArmRefusal::NotIdle),
                    static_cast<int>(c.offloadStart().refusal));
}

void test_led_patterns_cover_all_states() {
  NodeController c = ready(gcfg());
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::Idle),
                    static_cast<int>(c.led()));
  c.setTimeLocked(true);
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::TimeLocked),
                    static_cast<int>(c.led()));
  c.arm();
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::Armed),
                    static_cast<int>(c.led()));
  c.onManualMark(1.0);
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::Logging),
                    static_cast<int>(c.led()));
  c.setFault(true);  // fault overrides everything
  TEST_ASSERT_EQUAL(static_cast<int>(LedPattern::Fault),
                    static_cast<int>(c.led()));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_config_to_idle);
  RUN_TEST(test_arm_refused_when_sensor_missing);
  RUN_TEST(test_arm_refused_card_and_battery);
  RUN_TEST(test_arm_opens_fresh_indexed_file);
  RUN_TEST(test_g_trigger_fires_on_first_sample_flush_and_log);
  RUN_TEST(test_post_trigger_window_length);
  RUN_TEST(test_pretrigger_window_length_matches_config);
  RUN_TEST(test_tension_spike_on_channel3_triggers);
  RUN_TEST(test_radio_trigger_only_when_armed);
  RUN_TEST(test_manual_mark_triggers_then_annotates);
  RUN_TEST(test_low_battery_clean_stop_while_logging);
  RUN_TEST(test_watchdog_restart_rearms_on_fresh_file);
  RUN_TEST(test_rearm_not_armable_clears_flag);
  RUN_TEST(test_offload_transitions);
  RUN_TEST(test_led_patterns_cover_all_states);
  return UNITY_END();
}
