// Host unit tests for the Rev B dock / charge interlock (core/dock_state.h).
//
// Both sense lines are ACTIVE-LOW (open-drain, pull-ups): the input `level_high`
// is the raw pin level, so true = HIGH = idle/inactive and false = LOW = asserted.
//   * DOCK_DET LOW  = dock / charge power present -> must NOT arm, TX inhibited.
//   * CHG_STAT LOW  = charging; a ~2 Hz flash = charger safety-timer fault.
#include <unity.h>

#include <cstdint>

#include "core/dock_state.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// Idle (both HIGH): undocked, not charging, may arm, transmitter not inhibited.
void test_idle_high_is_undocked_and_armable() {
  DockState d;
  d.updateDockDetect(true);            // HIGH = undocked
  d.updateChargeStatus(true, 0);       // HIGH = not charging
  TEST_ASSERT_FALSE(d.docked());
  TEST_ASSERT_FALSE(d.charging());
  TEST_ASSERT_TRUE(d.mayArm());
  TEST_ASSERT_FALSE(d.transmitInhibited());
  TEST_ASSERT_FALSE(d.chargerTimerFault());
}

// DOCK_DET LOW = docked: the safety interlock forbids arming AND inhibits transmit.
void test_dock_low_blocks_arm_and_inhibits_transmit() {
  DockState d;
  d.updateDockDetect(false);           // LOW = docked (charge power present)
  TEST_ASSERT_TRUE(d.docked());
  TEST_ASSERT_FALSE(d.mayArm());       // must NOT arm while docked
  TEST_ASSERT_TRUE(d.transmitInhibited());  // transmitter inhibited while docked

  d.updateDockDetect(true);            // removed from the dock
  TEST_ASSERT_FALSE(d.docked());
  TEST_ASSERT_TRUE(d.mayArm());
  TEST_ASSERT_FALSE(d.transmitInhibited());
}

// CHG_STAT steady LOW = charging, and that alone is NOT a charger fault.
void test_charge_low_steady_is_charging_not_fault() {
  DockState d;
  d.updateChargeStatus(false, 0);      // LOW = charging
  d.updateChargeStatus(false, 500);    // still LOW a while later
  d.updateChargeStatus(false, 1500);
  TEST_ASSERT_TRUE(d.charging());
  TEST_ASSERT_FALSE(d.chargerTimerFault());
}

// CHG_STAT flashing ~2 Hz (toggle every 250 ms) = charger safety-timer fault.
void test_charge_flashing_2hz_is_charger_fault() {
  DockState d;
  bool level = true;
  std::uint32_t t = 0;
  // 8 toggles over ~1.75 s: well inside the 2 s window, >= 4 edges -> fault.
  for (int i = 0; i < 8; ++i) {
    level = !level;
    d.updateChargeStatus(level, t);
    t += 250;
  }
  TEST_ASSERT_TRUE(d.chargerTimerFault());
}

// A single connect/disconnect bounce (one edge) does NOT trip the fault.
void test_single_edge_is_not_a_fault() {
  DockState d;
  d.updateChargeStatus(true, 0);       // not charging
  d.updateChargeStatus(false, 100);    // one transition -> charging
  TEST_ASSERT_FALSE(d.chargerTimerFault());
}

// Old flashing ages out of the window: once CHG_STAT is steady again, the fault
// clears (the window only looks back kFlashWindowMs).
void test_fault_clears_when_flashing_stops() {
  DockState d;
  bool level = true;
  std::uint32_t t = 0;
  for (int i = 0; i < 8; ++i) { level = !level; d.updateChargeStatus(level, t); t += 250; }
  TEST_ASSERT_TRUE(d.chargerTimerFault());
  // Steady for > 2 s: the old edges fall out of the window.
  d.updateChargeStatus(level, t + 2500);
  TEST_ASSERT_FALSE(d.chargerTimerFault());
}

void test_reset_clears_everything() {
  DockState d;
  d.updateDockDetect(false);
  d.updateChargeStatus(false, 0);
  d.reset();
  TEST_ASSERT_FALSE(d.docked());
  TEST_ASSERT_FALSE(d.charging());
  TEST_ASSERT_TRUE(d.mayArm());
  TEST_ASSERT_FALSE(d.transmitInhibited());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_idle_high_is_undocked_and_armable);
  RUN_TEST(test_dock_low_blocks_arm_and_inhibits_transmit);
  RUN_TEST(test_charge_low_steady_is_charging_not_fault);
  RUN_TEST(test_charge_flashing_2hz_is_charger_fault);
  RUN_TEST(test_single_edge_is_not_a_fault);
  RUN_TEST(test_fault_clears_when_flashing_stops);
  RUN_TEST(test_reset_clears_everything);
  return UNITY_END();
}
