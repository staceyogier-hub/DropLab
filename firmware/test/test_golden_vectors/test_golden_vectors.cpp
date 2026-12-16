// Golden-vector tests for the LoRa control protocol (core/control_packet.h,
// core/radio_link.h). These pin the EXACT wire bytes so neither end can drift
// without this suite failing (Rule 10: the layout is fixed; change both ends or
// not at all).
//
// The hex below is TYPED BY HAND (produced once by an offline generator that
// calls the firmware's own encode()/crc16(), then transcribed here). The tests
// then prove two independent things against those fixed bytes:
//   * the Sync Master encoder (MasterLink::build*) reproduces them byte-for-byte;
//   * the node decoder (control::decode / NodeLink::onFrame) parses them back to
//     the original fields — i.e. the two ends agree on the wire.
// Because the expected bytes are constants (not produced by the code under test),
// a one-sided change to the codec is caught immediately.
//
// CRC BYTE ORDER (stated, and checked below): the CRC-16/CCITT-FALSE is stored
// LITTLE-ENDIAN at the end of the frame — command CRC in bytes [12,14) over
// bytes [0,12); reply CRC in bytes [20,22) over bytes [0,20). Low byte first.
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "core/control_packet.h"
#include "core/radio_link.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// Shared epoch for the three command vectors: a non-integer UTC second whose
// IEEE-754 double little-endian bytes are B4 E6 07 28 A1 C6 DA 41.
static constexpr double kEpoch = 1796900000.123456;

// --- item 1: the CRC-16/CCITT-FALSE check value -----------------------------
void test_crc16_check_value_123456789() {
  const char* s = "123456789";
  TEST_ASSERT_EQUAL_HEX16(
      0x29B1, control::crc16(reinterpret_cast<const std::uint8_t*>(s), 9));
}

// A second independent CRC anchor: the CRC of an empty span is the init value
// 0xFFFF (no bytes folded in), and one byte 0x00 folds predictably. Guards
// against someone "fixing" the init/xorout.
void test_crc16_empty_and_single_byte() {
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, control::crc16(nullptr, 0));
  const std::uint8_t zero = 0x00;
  TEST_ASSERT_EQUAL_HEX16(0xE1F0, control::crc16(&zero, 1));
}

// --- item 2: command golden vectors (built by master, parsed by node) -------

// Assert the master encoder reproduces `want` exactly, and that the node decoder
// recovers `cmd`/`seq`/`kEpoch` from the SAME fixed bytes.
static void checkCommandVector(control::Command cmd, std::uint16_t seq,
                               const std::uint8_t (&want)[control::kWireSize]) {
  // Encode side: the Sync Master builds the frame.
  MasterLink m;
  m.setTimeValid(true);  // arm/trigger/sync are gated until UTC is valid
  std::uint8_t got[control::kWireSize];
  std::size_t n = 0;
  switch (cmd) {
    case control::Command::Arm:     n = m.buildArm(seq, kEpoch, got, sizeof got); break;
    case control::Command::Trigger: n = m.buildTrigger(seq, kEpoch, got, sizeof got); break;
    case control::Command::Sync:    n = m.buildSync(seq, kEpoch, got, sizeof got); break;
    default: TEST_FAIL_MESSAGE("unexpected command in vector"); return;
  }
  TEST_ASSERT_EQUAL_UINT(control::kWireSize, n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, control::kWireSize);

  // CRC byte order: stored little-endian in [12,14) over [0,12).
  const std::uint16_t crc = control::crc16(want, 12);
  TEST_ASSERT_EQUAL_HEX8(crc & 0xFF, want[12]);         // low byte first
  TEST_ASSERT_EQUAL_HEX8((crc >> 8) & 0xFF, want[13]);  // high byte second

  // Decode side: the node parses the fixed bytes back to the original fields.
  NodeLink node;
  control::Packet p;
  TEST_ASSERT_TRUE(node.onFrame(want, control::kWireSize, p));
  TEST_ASSERT_EQUAL(static_cast<int>(cmd), static_cast<int>(p.command));
  TEST_ASSERT_EQUAL_UINT16(seq, p.sequence);
  TEST_ASSERT_EQUAL_DOUBLE(kEpoch, p.epoch);  // the double survives exactly
}

void test_golden_arm() {
  // seq 0x1234 -> LE 34 12 ; command 'A'=0x41 ; crc 0x39E8 -> LE E8 39
  const std::uint8_t want[control::kWireSize] = {
      0xAD, 0x41, 0x34, 0x12, 0xB4, 0xE6, 0x07,
      0x28, 0xA1, 0xC6, 0xDA, 0x41, 0xE8, 0x39};
  checkCommandVector(control::Command::Arm, 0x1234, want);
}

void test_golden_trigger() {
  // seq 0x1235 -> LE 35 12 ; command 'T'=0x54 ; crc 0x8A9E -> LE 9E 8A
  const std::uint8_t want[control::kWireSize] = {
      0xAD, 0x54, 0x35, 0x12, 0xB4, 0xE6, 0x07,
      0x28, 0xA1, 0xC6, 0xDA, 0x41, 0x9E, 0x8A};
  checkCommandVector(control::Command::Trigger, 0x1235, want);
}

void test_golden_sync() {
  // seq 0x1236 -> LE 36 12 ; command 'S'=0x53 ; crc 0x12EC -> LE EC 12
  const std::uint8_t want[control::kWireSize] = {
      0xAD, 0x53, 0x36, 0x12, 0xB4, 0xE6, 0x07,
      0x28, 0xA1, 0xC6, 0xDA, 0x41, 0xEC, 0x12};
  checkCommandVector(control::Command::Sync, 0x1236, want);
}

// --- item 2 (reverse): reply golden vector (built by node, parsed by master) -
void test_golden_reply() {
  // node_id "ADR-07" = 41 44 52 2D 30 37, zero-padded to 8 (00 00);
  // state 0x03 (Logging); battery_dV 0x27 (39 -> 3.9 V); time_source 0x03;
  // time_err_us 1234 = 0x000004D2 -> LE D2 04 00 00;
  // overrun_count 65536 = 0x00010000 -> LE 00 00 01 00; crc 0xA55E -> LE 5E A5.
  const std::uint8_t want[control::kReplyWireSize] = {
      0xAE, 0x41, 0x44, 0x52, 0x2D, 0x30, 0x37, 0x00, 0x00, 0x03, 0x27,
      0x03, 0xD2, 0x04, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x5E, 0xA5};

  // Encode side: the node builds its reply.
  control::NodeReply r;
  std::snprintf(r.node_id, sizeof r.node_id, "%s", "ADR-07");
  r.state = 3;
  r.battery_dV = 39;
  r.time_source = 3;
  r.time_err_us = 1234;
  r.overrun_count = 65536;
  NodeLink node;
  std::uint8_t got[control::kReplyWireSize];
  const std::size_t n = node.buildReply(r, got, sizeof got);
  TEST_ASSERT_EQUAL_UINT(control::kReplyWireSize, n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, control::kReplyWireSize);

  // CRC byte order: little-endian in [20,22) over [0,20).
  const std::uint16_t crc = control::crc16(want, 20);
  TEST_ASSERT_EQUAL_HEX8(crc & 0xFF, want[20]);
  TEST_ASSERT_EQUAL_HEX8((crc >> 8) & 0xFF, want[21]);

  // Decode side: the master parses the fixed bytes back to the original fields.
  control::NodeReply got_r;
  TEST_ASSERT_TRUE(control::decodeReply(want, control::kReplyWireSize, got_r));
  TEST_ASSERT_EQUAL_STRING("ADR-07", got_r.node_id);
  TEST_ASSERT_EQUAL_UINT8(3, got_r.state);
  TEST_ASSERT_EQUAL_UINT8(39, got_r.battery_dV);
  TEST_ASSERT_EQUAL_UINT8(3, got_r.time_source);
  TEST_ASSERT_EQUAL_UINT32(1234, got_r.time_err_us);
  TEST_ASSERT_EQUAL_UINT32(65536, got_r.overrun_count);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_crc16_check_value_123456789);
  RUN_TEST(test_crc16_empty_and_single_byte);
  RUN_TEST(test_golden_arm);
  RUN_TEST(test_golden_trigger);
  RUN_TEST(test_golden_sync);
  RUN_TEST(test_golden_reply);
  return UNITY_END();
}
