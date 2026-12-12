// Host unit tests for the LoRa control link over a simulated lossy / corrupting
// channel. The 14-byte command packet matches the restored SyncMaster.ino
// byte-for-byte (core/control_packet.h); the 0xAE node reply and the roll-call /
// slot / safety-gating logic (core/radio_link.h) are exercised here, plus the
// airtime figure (core/lora_airtime.h) and the two-nodes-agree-on-beacon-time
// property (core/timebase.h beacon discipline).
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "core/control_packet.h"
#include "core/lora_airtime.h"
#include "core/radio_link.h"
#include "core/timebase.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// Deterministic PRNG so the "lossy channel" tests are reproducible.
struct Lcg {
  std::uint32_t s;
  explicit Lcg(std::uint32_t seed) : s(seed) {}
  std::uint32_t next() {
    s = s * 1664525u + 1013904223u;
    return s;
  }
  bool chance(int pct) { return static_cast<int>(next() % 100u) < pct; }
};

static control::NodeReply makeReply(const char* id, std::uint8_t state,
                                    std::uint8_t dV, std::uint8_t tsrc,
                                    std::uint32_t err, std::uint32_t ovr) {
  control::NodeReply r;
  std::snprintf(r.node_id, sizeof r.node_id, "%s", id);
  r.state = state;
  r.battery_dV = dV;
  r.time_source = tsrc;
  r.time_err_us = err;
  r.overrun_count = ovr;
  return r;
}

// --- command packet codec (byte-for-byte vs the reference) ------------------

void test_crc16_ccitt_false_vector() {
  const char* s = "123456789";
  TEST_ASSERT_EQUAL_HEX16(
      0x29B1, control::crc16(reinterpret_cast<const std::uint8_t*>(s), 9));
}

// Encode on the master, decode on the node — the two ends interoperate, and the
// wire bytes are exactly the reference layout (magic, ASCII command, LE fields).
void test_encode_master_decode_node() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t buf[control::kWireSize];
  const std::uint16_t seq = m.nextSequence();
  const double epoch = 1700000000.5;  // a non-integer UTC second (double!)
  const std::size_t n = m.buildSync(seq, epoch, buf, sizeof buf);
  TEST_ASSERT_EQUAL_UINT(control::kWireSize, n);

  // Byte-for-byte: magic 0xAD, command 'S', seq LE, crc LE over [0,12).
  TEST_ASSERT_EQUAL_HEX8(0xAD, buf[0]);
  TEST_ASSERT_EQUAL_HEX8('S', buf[1]);
  TEST_ASSERT_EQUAL_UINT8(seq & 0xFF, buf[2]);
  TEST_ASSERT_EQUAL_UINT8((seq >> 8) & 0xFF, buf[3]);
  const std::uint16_t crc = static_cast<std::uint16_t>(buf[12] | (buf[13] << 8));
  TEST_ASSERT_EQUAL_HEX16(control::crc16(buf, 12), crc);

  control::Packet q;
  TEST_ASSERT_TRUE(control::decode(buf, n, q));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Sync),
                    static_cast<int>(q.command));
  TEST_ASSERT_EQUAL_UINT16(seq, q.sequence);
  TEST_ASSERT_EQUAL_DOUBLE(epoch, q.epoch);  // double survives exactly
}

void test_disarm_command_decodes() {
  MasterLink m;
  std::uint8_t buf[control::kWireSize];
  const std::size_t n = m.buildDisarm(m.nextSequence(), 1.0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_UINT(control::kWireSize, n);
  TEST_ASSERT_EQUAL_HEX8('D', buf[1]);
  control::Packet q;
  TEST_ASSERT_TRUE(control::decode(buf, n, q));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Disarm),
                    static_cast<int>(q.command));
}

void test_bad_magic_and_crc_rejected() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t buf[control::kWireSize];
  const std::size_t n = m.buildArm(m.nextSequence(), 0.0, buf, sizeof buf);
  control::Packet q;

  std::uint8_t bad_magic[control::kWireSize];
  std::memcpy(bad_magic, buf, n);
  bad_magic[0] = 0x00;
  TEST_ASSERT_FALSE(control::decode(bad_magic, n, q));

  std::uint8_t bad_crc[control::kWireSize];
  std::memcpy(bad_crc, buf, n);
  bad_crc[5] ^= 0xFF;  // corrupt a body byte -> CRC mismatch
  TEST_ASSERT_FALSE(control::decode(bad_crc, n, q));

  std::uint8_t bad_cmd[control::kWireSize];
  std::memcpy(bad_cmd, buf, n);
  bad_cmd[1] = 'Z';            // unknown command
  bad_cmd[12] = 0; bad_cmd[13] = 0;
  const std::uint16_t c = control::crc16(bad_cmd, 12);  // fix CRC so only cmd is bad
  bad_cmd[12] = c & 0xFF; bad_cmd[13] = (c >> 8) & 0xFF;
  TEST_ASSERT_FALSE(control::decode(bad_cmd, n, q));
}

// --- node reply packet (0xAE) -----------------------------------------------

void test_reply_roundtrip_node_to_master() {
  NodeLink node;
  const control::NodeReply r =
      makeReply("ADR-03", /*state=*/2, /*dV=*/39, /*tsrc=*/3,
                /*err=*/1234, /*ovr=*/7);
  std::uint8_t buf[control::kReplyWireSize];
  const std::size_t n = node.buildReply(r, buf, sizeof buf);
  TEST_ASSERT_EQUAL_UINT(control::kReplyWireSize, n);
  TEST_ASSERT_EQUAL_HEX8(0xAE, buf[0]);

  control::NodeReply got;
  TEST_ASSERT_TRUE(control::decodeReply(buf, n, got));
  TEST_ASSERT_EQUAL_STRING("ADR-03", got.node_id);
  TEST_ASSERT_EQUAL_UINT8(2, got.state);
  TEST_ASSERT_EQUAL_UINT8(39, got.battery_dV);
  TEST_ASSERT_EQUAL_UINT8(3, got.time_source);
  TEST_ASSERT_EQUAL_UINT32(1234, got.time_err_us);
  TEST_ASSERT_EQUAL_UINT32(7, got.overrun_count);

  // A corrupted reply byte is rejected.
  buf[10] ^= 0xFF;
  TEST_ASSERT_FALSE(control::decodeReply(buf, n, got));
}

// A command packet must not decode as a reply and vice-versa (magics differ).
void test_command_and_reply_do_not_cross_decode() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t cmd[control::kWireSize];
  const std::size_t cn = m.buildPing(m.nextSequence(), 0.0, cmd, sizeof cmd);
  control::NodeReply r;
  TEST_ASSERT_FALSE(control::decodeReply(cmd, cn, r));  // 0xAD != 0xAE

  const control::NodeReply rr = makeReply("ADR-01", 0, 40, 0, 0, 0);
  std::uint8_t rep[control::kReplyWireSize];
  NodeLink node;
  const std::size_t rn = node.buildReply(rr, rep, sizeof rep);
  control::Packet p;
  TEST_ASSERT_FALSE(control::decode(rep, rn, p));  // 0xAE != 0xAD
}

// --- link dedup / corruption (the 3x-repeat safety) -------------------------

void test_nodelink_accepts_new_rejects_repeated_sequence() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t arm[control::kWireSize];
  const std::size_t n = m.buildArm(m.nextSequence(), 0.0, arm, sizeof arm);

  NodeLink node;
  control::Packet pkt;
  TEST_ASSERT_TRUE(node.onFrame(arm, n, pkt));   // first copy accepted
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Arm),
                    static_cast<int>(pkt.command));
  TEST_ASSERT_FALSE(node.onFrame(arm, n, pkt));  // repeat (same seq) ignored
  TEST_ASSERT_FALSE(node.onFrame(arm, n, pkt));  // and again
}

void test_nodelink_rejects_stale_sequence() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t s1[control::kWireSize], s2[control::kWireSize];
  m.buildSync(100, 1.0, s1, sizeof s1);
  m.buildSync(101, 2.0, s2, sizeof s2);
  NodeLink node;
  control::Packet pkt;
  TEST_ASSERT_TRUE(node.onFrame(s2, sizeof s2, pkt));   // seq 101 first
  TEST_ASSERT_FALSE(node.onFrame(s1, sizeof s1, pkt));  // seq 100 is stale
}

void test_corrupted_stream_never_arms() {
  MasterLink m;
  m.setTimeValid(true);
  std::uint8_t arm[control::kWireSize];
  const std::size_t n = m.buildArm(m.nextSequence(), 0.0, arm, sizeof arm);
  NodeLink node;
  Lcg rng(0xC0FFEE);
  bool armed = false;
  for (int r = 0; r < 200; ++r) {
    std::uint8_t f[control::kWireSize];
    std::memcpy(f, arm, n);
    f[rng.next() % control::kWireSize] ^= 0xFF;
    control::Packet pkt;
    if (node.onFrame(f, n, pkt) && pkt.command == control::Command::Arm)
      armed = true;
  }
  TEST_ASSERT_FALSE(armed);
}

// --- safety gating: transmit inhibit, no-TX-before-UTC ----------------------

void test_transmit_inhibit_emits_nothing() {
  MasterLink m;
  m.setTimeValid(true);
  m.setTransmitInhibit(true);
  std::uint8_t b[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(0, m.buildArm(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildTrigger(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildSync(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildPing(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildDisarm(m.nextSequence(), 0.0, b, sizeof b));
  m.setTransmitInhibit(false);
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(m.nextSequence(), 0.0, b, sizeof b));
}

void test_no_beacon_or_arm_before_utc_valid() {
  MasterLink m;  // time not valid yet
  std::uint8_t b[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(0, m.buildSync(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildArm(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(0, m.buildTrigger(m.nextSequence(), 0.0, b, sizeof b));
  // Ping and disarm are allowed without UTC (roll-call / safe stop).
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildPing(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildDisarm(m.nextSequence(), 0.0, b, sizeof b));
  m.setTimeValid(true);
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildSync(m.nextSequence(), 0.0, b, sizeof b));
  TEST_ASSERT_EQUAL_UINT(control::kWireSize,
                         m.buildArm(m.nextSequence(), 0.0, b, sizeof b));
}

// --- roll-call: slots, all appear, a silent node blocks arming --------------

void test_rollcall_slots_distinct_for_expected_nodes() {
  // Every expected id maps to a distinct index, and the slots are distinct and
  // ordered, so 11 replies never collide.
  std::uint32_t last = 0;
  for (std::uint8_t i = 0; i < config::kExpectedNodeCount; ++i) {
    const int idx = expectedNodeIndex(config::kExpectedNodeIds[i]);
    TEST_ASSERT_EQUAL_INT(i, idx);
    const std::uint32_t off = replySlotOffsetMs(idx);
    if (i > 0) TEST_ASSERT_TRUE(off > last);
    last = off;
    // Slot wide enough to clear one reply's airtime.
    TEST_ASSERT_TRUE(config::kReplySlotMs >= 60);
  }
  TEST_ASSERT_EQUAL_INT(-1, expectedNodeIndex("NOPE"));
  TEST_ASSERT_EQUAL_INT(-1, expectedNodeIndex("ADR-99"));
}

void test_rollcall_all_appear_and_silent_node_blocks_arm() {
  MasterLink m;
  const std::uint8_t N = config::kExpectedNodeCount;
  NodeLink node;
  // All but the last reply.
  for (std::uint8_t i = 0; i + 1 < N; ++i) {
    const control::NodeReply r =
        makeReply(config::kExpectedNodeIds[i], 1, 40, 3, 10, 0);
    std::uint8_t buf[control::kReplyWireSize];
    const std::size_t n = node.buildReply(r, buf, sizeof buf);
    TEST_ASSERT_TRUE(m.onReply(buf, n, /*now_ms=*/1000 + i));
  }
  TEST_ASSERT_EQUAL_UINT8(N - 1, m.seenCount());
  TEST_ASSERT_FALSE(m.allExpectedSeen());  // one silent -> arming must be blocked

  // The last node answers; now the roll-call is complete.
  const control::NodeReply last =
      makeReply(config::kExpectedNodeIds[N - 1], 1, 38, 2, 20, 3);
  std::uint8_t buf[control::kReplyWireSize];
  const std::size_t n = node.buildReply(last, buf, sizeof buf);
  TEST_ASSERT_TRUE(m.onReply(buf, n, 2000));
  TEST_ASSERT_EQUAL_UINT8(N, m.seenCount());
  TEST_ASSERT_TRUE(m.allExpectedSeen());
  // Fields landed in the right slot.
  TEST_ASSERT_EQUAL_STRING(config::kExpectedNodeIds[N - 1], m.slot(N - 1).node_id);
  TEST_ASSERT_EQUAL_UINT32(3, m.slot(N - 1).overrun_count);

  // A reply from an unexpected id is rejected and changes nothing.
  const control::NodeReply bogus = makeReply("GHOST", 1, 40, 3, 0, 0);
  const std::size_t bn = node.buildReply(bogus, buf, sizeof buf);
  TEST_ASSERT_FALSE(m.onReply(buf, bn, 3000));
  TEST_ASSERT_EQUAL_UINT8(N, m.seenCount());
}

// --- 30% packet loss: all nodes arm, trigger once, disarm -------------------

void test_arm_trigger_disarm_under_30pct_loss() {
  MasterLink m;
  m.setTimeValid(true);
  const int N = config::kExpectedNodeCount;
  NodeLink nodes[MasterLink::kMaxNodes];
  bool got_arm[MasterLink::kMaxNodes] = {false};
  bool got_trig[MasterLink::kMaxNodes] = {false};
  bool got_disarm[MasterLink::kMaxNodes] = {false};
  Lcg rng(0x5EED);
  const int kRepeats = 12;

  auto blast = [&](std::size_t len, const std::uint8_t* frame, char want,
                   bool* flag) {
    for (int r = 0; r < kRepeats; ++r)
      for (int i = 0; i < N; ++i) {
        if (rng.chance(30)) continue;  // 30% loss on this hop
        control::Packet pkt;
        if (nodes[i].onFrame(frame, len, pkt) &&
            static_cast<char>(pkt.command) == want)
          flag[i] = true;
      }
  };

  std::uint8_t arm[control::kWireSize];
  std::size_t an = m.buildArm(m.nextSequence(), 1.0, arm, sizeof arm);
  blast(an, arm, 'A', got_arm);

  std::uint8_t trig[control::kWireSize];
  std::size_t tn = m.buildTrigger(m.nextSequence(), 2.0, trig, sizeof trig);
  blast(tn, trig, 'T', got_trig);

  std::uint8_t dis[control::kWireSize];
  std::size_t dn = m.buildDisarm(m.nextSequence(), 3.0, dis, sizeof dis);
  blast(dn, dis, 'D', got_disarm);

  int a = 0, t = 0, d = 0;
  for (int i = 0; i < N; ++i) {
    a += got_arm[i];
    t += got_trig[i];
    d += got_disarm[i];
  }
  std::printf("30%% loss x%d: arm %d/%d, trigger %d/%d, disarm %d/%d\n",
              kRepeats, a, N, t, N, d, N);
  TEST_ASSERT_EQUAL_INT(N, a);
  TEST_ASSERT_EQUAL_INT(N, t);
  TEST_ASSERT_EQUAL_INT(N, d);
}

// --- airtime figure ---------------------------------------------------------

void test_airtime_figure() {
  // Fixed formula anchors (Semtech AN1200.13), 14-byte control packet, SF7/CR4-5,
  // preamble 8, explicit header, CRC on: 46.336 ms at BW125, 11.584 ms at BW500.
  const double t125 = lora::timeOnAirMs(7, 125000.0, 5, 14, 8, true, true, false);
  const double t500 = lora::timeOnAirMs(7, 500000.0, 5, 14, 8, true, true, false);
  std::printf("control-packet airtime: BW125=%.3f ms  BW500=%.3f ms\n", t125, t500);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 46.336f, static_cast<float>(t125));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 11.584f, static_cast<float>(t500));
  // The configured airtime constant must equal the formula evaluated at the
  // CONFIGURED parameters, so it stays correct when the bandwidth default moves.
  const double tcfg = lora::timeOnAirMs(
      config::kLoraSpreadingFactor, static_cast<double>(config::kLoraBandwidthHz),
      config::kLoraCodingRateDenom, 14, config::kLoraPreambleSymbols,
      config::kLoraExplicitHeader, config::kLoraCrcOn, config::kLoraLowDataRateOpt);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, static_cast<float>(tcfg),
                           static_cast<float>(config::kLoraAirtimeMs));
}

// --- two nodes agree on beacon time (double epoch) --------------------------

void test_two_nodes_agree_on_beacon_time() {
  Timebase a, b;
  const double latency = Timebase::defaultConfig().beacon_latency_s;
  auto tickA = [](double t) {
    return static_cast<std::uint64_t>(std::llround(1.0e6 * (1.0 + 30e-6) * t));
  };
  auto tickB = [](double t) {
    return static_cast<std::uint64_t>(std::llround(1.0e6 * (1.0 - 25e-6) * t));
  };
  for (int s = 0; s <= 120; ++s) {
    const double recv = static_cast<double>(s) + latency;
    a.onBeacon(tickA(recv), static_cast<double>(s));
    b.onBeacon(tickB(recv), static_cast<double>(s));
    a.service(tickA(recv));
    b.service(tickB(recv));
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Timebase::State::Beacon),
                    static_cast<int>(a.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Timebase::State::Beacon),
                    static_cast<int>(b.state()));
  double worst = 0.0;
  for (double t = 100.0; t <= 120.0; t += 0.1) {
    const double d = std::fabs(a.toUtc(tickA(t)) - b.toUtc(tickB(t)));
    if (d > worst) worst = d;
  }
  std::printf("two-node beacon agreement worst-case = %.1f us\n", worst * 1e6);
  TEST_ASSERT_TRUE(worst < 1.0e-3);  // agree within 1 ms (stated figure)
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_crc16_ccitt_false_vector);
  RUN_TEST(test_encode_master_decode_node);
  RUN_TEST(test_disarm_command_decodes);
  RUN_TEST(test_bad_magic_and_crc_rejected);
  RUN_TEST(test_reply_roundtrip_node_to_master);
  RUN_TEST(test_command_and_reply_do_not_cross_decode);
  RUN_TEST(test_nodelink_accepts_new_rejects_repeated_sequence);
  RUN_TEST(test_nodelink_rejects_stale_sequence);
  RUN_TEST(test_corrupted_stream_never_arms);
  RUN_TEST(test_transmit_inhibit_emits_nothing);
  RUN_TEST(test_no_beacon_or_arm_before_utc_valid);
  RUN_TEST(test_rollcall_slots_distinct_for_expected_nodes);
  RUN_TEST(test_rollcall_all_appear_and_silent_node_blocks_arm);
  RUN_TEST(test_arm_trigger_disarm_under_30pct_loss);
  RUN_TEST(test_airtime_figure);
  RUN_TEST(test_two_nodes_agree_on_beacon_time);
  return UNITY_END();
}
