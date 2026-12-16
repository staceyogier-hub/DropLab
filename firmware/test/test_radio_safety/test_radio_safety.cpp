// Safety-behaviour tests for the LoRa control link (core/control_packet.h,
// core/radio_link.h, core/node_state.h). Each requirement from the radio-protocol
// verification is a NAMED test here:
//
//   item 4a  test_single_bit_flip_never_arms_triggers_disarms
//   item 4b  test_valid_crc_wrong_magic_rejected
//   item 4c  test_replayed_arm_is_ignored
//   item 4d  test_disarm_always_works_including_while_logging
//   item 4e  test_node_hears_nothing_keeps_state_and_keeps_logging
//   item 5   test_node_transmitter_inhibited_by_default_no_hal_send
//   item 5   test_node_single_transmit_choke_and_receive_while_inhibited
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "core/control_packet.h"
#include "core/node_state.h"
#include "core/radio_link.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// A fake radio HAL that only counts/records sends. Satisfies the duck-typed
// `Radio` that NodeLink::transmit needs (bool send(const uint8_t*, size_t)), and
// mirrors hal::IRadio::send, so this is exactly the boundary the firmware uses.
struct FakeRadio {
  int sends = 0;
  std::size_t last_len = 0;
  std::uint8_t last[control::kReplyWireSize] = {0};
  bool send(const std::uint8_t* buf, std::size_t len) {
    ++sends;
    last_len = len;
    if (len <= sizeof last) std::memcpy(last, buf, len);
    return true;
  }
};

// A NodeController booted and ready to arm (sensors + card healthy), mirroring
// the helper in test_node_state.
static NodeController readyController() {
  NodeConfig cfg = NodeConfig::defaultConfig();
  cfg.g_threshold = 3.0f;
  cfg.debounce_ms = 50;
  cfg.post_trigger_s = 10.0f;
  NodeController c(cfg);
  c.setSensorsHealthy(true);
  c.setCardReady(true);
  c.configComplete(false);
  return c;
}

// ---- item 4a: a single flipped bit never arms / triggers / disarms ----------
// CRC-16 catches every 1-bit error, so EVERY single-bit flip of a valid frame is
// rejected by the node — it can never be mistaken for a (different) command.
void test_single_bit_flip_never_arms_triggers_disarms() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t arm[control::kWireSize], trig[control::kWireSize],
      dis[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(m.nextSequence(), 1.0, arm, sizeof arm));
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildTrigger(m.nextSequence(), 2.0, trig, sizeof trig));
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildDisarm(m.nextSequence(), 3.0, dis, sizeof dis));

  const std::uint8_t* frames[] = {arm, trig, dis};
  int rejected = 0;
  for (const std::uint8_t* frame : frames) {
    for (std::size_t bit = 0; bit < control::kWireSize * 8; ++bit) {
      std::uint8_t f[control::kWireSize];
      std::memcpy(f, frame, control::kWireSize);
      f[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
      NodeLink node;  // fresh: no sequence history to interfere
      control::Packet p;
      // Every single-bit corruption must be rejected (false). If it is somehow
      // accepted, the command must at least not be a real actionable command —
      // but with CRC-16 it never is, so we assert outright rejection.
      TEST_ASSERT_FALSE(node.onFrame(f, control::kWireSize, p));
      ++rejected;
    }
  }
  TEST_ASSERT_EQUAL_INT(3 * static_cast<int>(control::kWireSize) * 8, rejected);
}

// ---- item 4b: a frame with a VALID CRC but the wrong magic is ignored --------
void test_valid_crc_wrong_magic_rejected() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t arm[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(m.nextSequence(), 1.0, arm, sizeof arm));

  // Corrupt ONLY the magic, then recompute the CRC so the frame is internally
  // consistent (valid CRC) — the magic check must still reject it.
  std::uint8_t f[control::kWireSize];
  std::memcpy(f, arm, control::kWireSize);
  f[0] = 0x00;  // not kMagic (0xAD), not kReplyMagic (0xAE)
  const std::uint16_t crc = control::crc16(f, 12);
  f[12] = static_cast<std::uint8_t>(crc & 0xFF);
  f[13] = static_cast<std::uint8_t>((crc >> 8) & 0xFF);

  // Sanity: the CRC really is valid now.
  TEST_ASSERT_EQUAL_HEX16(crc, static_cast<std::uint16_t>(f[12] | (f[13] << 8)));

  control::Packet p;
  TEST_ASSERT_FALSE(control::decode(f, control::kWireSize, p));  // magic enforced
  NodeLink node;
  TEST_ASSERT_FALSE(node.onFrame(f, control::kWireSize, p));

  // And the reply magic (0xAE) must not decode as a command either.
  f[0] = control::kReplyMagic;
  const std::uint16_t crc2 = control::crc16(f, 12);
  f[12] = static_cast<std::uint8_t>(crc2 & 0xFF);
  f[13] = static_cast<std::uint8_t>((crc2 >> 8) & 0xFF);
  TEST_ASSERT_FALSE(control::decode(f, control::kWireSize, p));
}

// ---- item 4c: a replayed ARM (old sequence) is ignored ----------------------
void test_replayed_arm_is_ignored() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t arm100[control::kWireSize], sync101[control::kWireSize];
  // ARM at seq 100, then a later SYNC at seq 101.
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(100, 1.0, arm100, sizeof arm100));
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildSync(101, 2.0, sync101, sizeof sync101));

  NodeLink node;
  control::Packet p;
  TEST_ASSERT_TRUE(node.onFrame(arm100, control::kWireSize, p));   // ARM accepted
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Arm),
                    static_cast<int>(p.command));
  TEST_ASSERT_TRUE(node.onFrame(sync101, control::kWireSize, p));  // seq advances

  // Now a captured-and-replayed copy of the ORIGINAL arm (seq 100) arrives again.
  // It is stale (<= last accepted seq) and must be rejected — no re-arm.
  TEST_ASSERT_FALSE(node.onFrame(arm100, control::kWireSize, p));
  // A genuinely new ARM (fresh sequence) is still accepted (dedup, not deaf).
  std::uint8_t arm102[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(102, 3.0, arm102, sizeof arm102));
  TEST_ASSERT_TRUE(node.onFrame(arm102, control::kWireSize, p));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Arm),
                    static_cast<int>(p.command));
}

// ---- item 4d: disarm always works, including mid-capture (LOGGING) -----------
void test_disarm_always_works_including_while_logging() {
  // From ARMED (no trigger yet): disarm closes the header-only file -> IDLE.
  {
    NodeController c = readyController();
    c.arm();
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Armed),
                      static_cast<int>(c.state()));
    NodeOutcome o = c.disarm();
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                      static_cast<int>(c.state()));
    TEST_ASSERT_TRUE(o.close_file);
    TEST_ASSERT_TRUE(o.persist_armed_changed && !o.persist_armed_value);
  }
  // From LOGGING (a trigger has fired, samples streaming): disarm stops the
  // capture cleanly by moving to POST (drain the tail, then close) — it is never
  // refused because of the state.
  {
    NodeController c = readyController();
    c.arm();
    c.onManualMark(1000.0);  // fire a trigger -> LOGGING
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                      static_cast<int>(c.state()));
    c.disarm();
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Post),
                      static_cast<int>(c.state()));
    NodeOutcome o = c.postDrained();  // main.cpp drains the tail
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Idle),
                      static_cast<int>(c.state()));
    TEST_ASSERT_TRUE(o.close_file);  // the file is closed, not left dangling
  }
}

// ---- item 4e: a node that hears nothing keeps its state and keeps logging ----
void test_node_hears_nothing_keeps_state_and_keeps_logging() {
  NodeController c = readyController();
  c.arm();
  c.onManualMark(1000.0);  // -> LOGGING at t=1000
  TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                    static_cast<int>(c.state()));

  // No radio frame is ever delivered (the master is silent). Samples keep being
  // drained and time keeps advancing, but WELL within the 10 s post-trigger
  // window: the node must stay in LOGGING (it keeps writing), not stop.
  for (int i = 1; i <= 50; ++i) {
    const double t = 1000.0 + 0.1 * i;  // up to t=1005, < 1000+10
    c.onSample(t, 0.0f, true, 0.0f, false);  // benign samples, no new trigger
    c.onTime(t);
    TEST_ASSERT_EQUAL(static_cast<int>(NodeState::Logging),
                      static_cast<int>(c.state()));
  }

  // And the link itself, having received nothing, holds no sequence state and so
  // can never have acted on a phantom command.
  NodeLink node;
  TEST_ASSERT_FALSE(node.haveSeen());
}

// ---- item 5: the node transmitter is INHIBITED by default; while inhibited no
//              byte reaches the radio HAL, but the node still RECEIVES ----------
void test_node_transmitter_inhibited_by_default_no_hal_send() {
  NodeLink node;
  TEST_ASSERT_TRUE(node.transmitInhibited());  // power-up default = INHIBITED

  // Prepare a reply (building is allowed while inhibited — it does not transmit).
  control::NodeReply r;
  std::snprintf(r.node_id, sizeof r.node_id, "%s", config::kExpectedNodeIds[0]);
  r.state = 1;
  r.battery_dV = 40;
  std::uint8_t frame[control::kReplyWireSize];
  const std::size_t n = node.buildReply(r, frame, sizeof frame);
  TEST_ASSERT_EQUAL_UINT(control::kReplyWireSize, n);

  // Transmitting through the single choke while inhibited reaches the HAL ZERO
  // times (this is the property that keeps a node silent in/near the aircraft).
  FakeRadio radio;
  TEST_ASSERT_FALSE(node.transmit(radio, frame, n));
  TEST_ASSERT_EQUAL_INT(0, radio.sends);

  // RECEIVE must still work while inhibited: the node has to keep hearing the
  // master's arm/trigger/sync/disarm even with its own transmitter off.
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t cmd[control::kWireSize];
  const std::size_t cn = m.buildArm(m.nextSequence(), 1.0, cmd, sizeof cmd);
  control::Packet p;
  TEST_ASSERT_TRUE(node.onFrame(cmd, cn, p));  // received while inhibited
  TEST_ASSERT_EQUAL_INT(0, radio.sends);       // ...and still nothing transmitted
}

// ---- item 5: transmit() is the single choke; enabling lets the frame through -
void test_node_single_transmit_choke_and_receive_while_inhibited() {
  NodeLink node;
  control::NodeReply r;
  std::snprintf(r.node_id, sizeof r.node_id, "%s", config::kExpectedNodeIds[2]);
  r.state = 3;
  r.battery_dV = 39;
  std::uint8_t frame[control::kReplyWireSize];
  const std::size_t n = node.buildReply(r, frame, sizeof frame);

  FakeRadio radio;
  // Inhibited (default): no send.
  TEST_ASSERT_FALSE(node.transmit(radio, frame, n));
  TEST_ASSERT_EQUAL_INT(0, radio.sends);

  // Operator / master enables the node transmitter: now the SAME frame reaches
  // the HAL exactly once, unchanged.
  node.setTransmitInhibit(false);
  TEST_ASSERT_TRUE(node.transmit(radio, frame, n));
  TEST_ASSERT_EQUAL_INT(1, radio.sends);
  TEST_ASSERT_EQUAL_UINT(control::kReplyWireSize, radio.last_len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(frame, radio.last, control::kReplyWireSize);

  // Re-inhibit: silent again.
  node.setTransmitInhibit(true);
  TEST_ASSERT_FALSE(node.transmit(radio, frame, n));
  TEST_ASSERT_EQUAL_INT(1, radio.sends);  // unchanged
}

// item 9  roll-call identity honesty (owner decision 2026-12-12): a node answers
// the roll-call ONLY with a recognised roster id. An un-provisioned node (no
// node_id) or one whose id is not in the 12-entry roster stays SILENT rather
// than reply under another node's identity (false "present") or collide in
// slot 0. rollCallReplyPlan() is the single decision both main.cpp and the test
// use.

// A node with no id (null) or an empty id must not answer — and must not touch
// the caller's slot value.
void test_rollcall_silent_without_node_id() {
  std::uint32_t slot = 0xFFFFFFFFu;
  TEST_ASSERT_FALSE(rollCallReplyPlan(nullptr, &slot));
  TEST_ASSERT_FALSE(rollCallReplyPlan("", &slot));
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, slot);  // untouched on a silent decision
}

// An id that is not one of the roster entries must not answer — a bench id and a
// sling-leg CSV row id are both NOT roll-call roster ids.
void test_rollcall_silent_for_unrostered_id() {
  std::uint32_t slot = 7u;
  TEST_ASSERT_FALSE(rollCallReplyPlan("BENCH-STRUCT", &slot));
  TEST_ASSERT_FALSE(rollCallReplyPlan("SLING-L1", &slot));
  TEST_ASSERT_EQUAL_UINT32(7u, slot);
}

// A rostered id answers in the slot derived from its roster index — slot 0 for
// the first entry, and matching the shared replySlotOffsetMs() for a later one
// (so both ends agree on the slot).
void test_rollcall_replies_in_assigned_slot_for_rostered_id() {
  std::uint32_t slot = 0xFFFFFFFFu;
  TEST_ASSERT_TRUE(rollCallReplyPlan(config::kExpectedNodeIds[0], &slot));
  TEST_ASSERT_EQUAL_UINT32(0u, slot);

  const int i = expectedNodeIndex("CANOPY");
  TEST_ASSERT_TRUE(i > 0);  // CANOPY is a mid-roster entry
  slot = 0u;
  TEST_ASSERT_TRUE(rollCallReplyPlan("CANOPY", &slot));
  TEST_ASSERT_EQUAL_UINT32(replySlotOffsetMs(i), slot);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_single_bit_flip_never_arms_triggers_disarms);
  RUN_TEST(test_valid_crc_wrong_magic_rejected);
  RUN_TEST(test_replayed_arm_is_ignored);
  RUN_TEST(test_disarm_always_works_including_while_logging);
  RUN_TEST(test_node_hears_nothing_keeps_state_and_keeps_logging);
  RUN_TEST(test_node_transmitter_inhibited_by_default_no_hal_send);
  RUN_TEST(test_node_single_transmit_choke_and_receive_while_inhibited);
  RUN_TEST(test_rollcall_silent_without_node_id);
  RUN_TEST(test_rollcall_silent_for_unrostered_id);
  RUN_TEST(test_rollcall_replies_in_assigned_slot_for_rostered_id);
  return UNITY_END();
}
