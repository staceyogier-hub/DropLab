// Host unit tests for the LoRa control link (core/control_packet.h,
// core/radio_link.h) over a simulated lossy / corrupting channel, plus the
// two-nodes-agree-on-beacon-time property (core/timebase.h beacon discipline).
//
// The packet layout is RECONSTRUCTED and UNVERIFIED (see core/control_packet.h);
// both ends here use the same definition, so these tests validate the LINK
// behaviour, not interop with the (missing) original SyncMaster.ino.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "core/control_packet.h"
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
  // Returns true with probability pct/100.
  bool chance(int pct) { return static_cast<int>(next() % 100u) < pct; }
};

// --- packet codec -----------------------------------------------------------

void test_crc16_ccitt_false_vector() {
  const char* s = "123456789";
  TEST_ASSERT_EQUAL_HEX16(
      0x29B1, control::crc16(reinterpret_cast<const std::uint8_t*>(s), 9));
}

void test_encode_decode_roundtrip() {
  control::Packet p;
  p.command = control::Command::Sync;
  p.sequence = 0x1234;
  p.epoch = 1700000000ULL;
  std::uint8_t buf[control::kWireSize];
  TEST_ASSERT_EQUAL_UINT(control::kWireSize, control::encode(p, buf, sizeof buf));
  TEST_ASSERT_EQUAL_HEX8(0xAD, buf[0]);

  control::Packet q;
  TEST_ASSERT_TRUE(control::decode(buf, sizeof buf, q));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Sync),
                    static_cast<int>(q.command));
  TEST_ASSERT_EQUAL_UINT16(0x1234, q.sequence);
  TEST_ASSERT_EQUAL_UINT64(1700000000ULL, q.epoch);
}

void test_bad_magic_and_crc_rejected() {
  control::Packet p;
  p.command = control::Command::Arm;
  p.sequence = 7;
  std::uint8_t buf[control::kWireSize];
  control::encode(p, buf, sizeof buf);
  control::Packet q;

  std::uint8_t bad_magic[control::kWireSize];
  std::memcpy(bad_magic, buf, sizeof buf);
  bad_magic[0] = 0x00;
  TEST_ASSERT_FALSE(control::decode(bad_magic, sizeof buf, q));

  std::uint8_t bad_crc[control::kWireSize];
  std::memcpy(bad_crc, buf, sizeof buf);
  bad_crc[5] ^= 0xFF;  // corrupt a body byte -> CRC mismatch
  TEST_ASSERT_FALSE(control::decode(bad_crc, sizeof buf, q));
}

void test_status_pack_roundtrip() {
  control::NodeStatus s;
  s.node = 7;
  s.state = 3;
  s.battery_dV = 41;  // 4.1 V
  s.time_q = 2;
  const control::NodeStatus r = control::unpackStatus(control::packStatus(s));
  TEST_ASSERT_EQUAL_UINT8(7, r.node);
  TEST_ASSERT_EQUAL_UINT8(3, r.state);
  TEST_ASSERT_EQUAL_UINT8(41, r.battery_dV);
  TEST_ASSERT_EQUAL_UINT8(2, r.time_q);
}

// --- link dedup / corruption ------------------------------------------------

void test_nodelink_accepts_new_rejects_repeated_sequence() {
  MasterLink m;
  std::uint8_t arm[control::kWireSize];
  const std::size_t n = m.buildArm(arm, sizeof arm);

  NodeLink node;
  control::Packet pkt;
  TEST_ASSERT_TRUE(node.onFrame(arm, n, pkt));  // first copy accepted
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Arm),
                    static_cast<int>(pkt.command));
  // Same bytes again (a retransmit / duplicate) -> ignored.
  TEST_ASSERT_FALSE(node.onFrame(arm, n, pkt));
}

void test_nodelink_rejects_stale_sequence() {
  MasterLink m;
  std::uint8_t sync1[control::kWireSize], sync2[control::kWireSize];
  m.buildSync(100, sync1, sizeof sync1);  // seq 1
  m.buildSync(101, sync2, sizeof sync2);  // seq 2

  NodeLink node;
  control::Packet pkt;
  TEST_ASSERT_TRUE(node.onFrame(sync2, sizeof sync2, pkt));   // seq 2 first
  TEST_ASSERT_FALSE(node.onFrame(sync1, sizeof sync1, pkt));  // seq 1 is stale
}

void test_corrupted_stream_never_arms() {
  MasterLink m;
  std::uint8_t arm[control::kWireSize];
  const std::size_t n = m.buildArm(arm, sizeof arm);

  NodeLink node;
  Lcg rng(0xC0FFEE);
  bool armed = false;
  for (int r = 0; r < 100; ++r) {
    std::uint8_t f[control::kWireSize];
    std::memcpy(f, arm, n);
    f[rng.next() % control::kWireSize] ^= 0xFF;  // corrupt one byte
    control::Packet pkt;
    if (node.onFrame(f, n, pkt) && pkt.command == control::Command::Arm) {
      armed = true;
    }
  }
  TEST_ASSERT_FALSE(armed);  // a corrupted packet never arms
}

void test_arm_under_30pct_loss_arms_all_nodes() {
  MasterLink m;
  std::uint8_t arm[control::kWireSize];
  const std::size_t n = m.buildArm(arm, sizeof arm);  // one logical arm command

  const int N = config::kExpectedNodeCount;  // 11 expected nodes
  NodeLink nodes[MasterLink::kMaxNodes];
  bool armed[MasterLink::kMaxNodes] = {false};
  Lcg rng(0x5EED);
  const int kRetransmits = 12;  // Sync Master resends the arm (same bytes)

  for (int r = 0; r < kRetransmits; ++r) {
    for (int i = 0; i < N; ++i) {
      if (rng.chance(30)) continue;  // 30% of packets dropped on this hop
      control::Packet pkt;
      if (nodes[i].onFrame(arm, n, pkt) &&
          pkt.command == control::Command::Arm) {
        armed[i] = true;
      }
    }
  }
  int count = 0;
  for (int i = 0; i < N; ++i)
    if (armed[i]) ++count;
  std::printf("arm over 30%% loss, %d retransmits: %d/%d nodes armed\n",
              kRetransmits, count, N);
  TEST_ASSERT_EQUAL_INT(N, count);  // every node eventually armed
}

void test_ping_reply_updates_rollcall() {
  MasterLink m;
  std::uint8_t ping[control::kWireSize];
  const std::size_t pn = m.buildPing(ping, sizeof ping);

  NodeLink node;
  control::Packet got;
  TEST_ASSERT_TRUE(node.onFrame(ping, pn, got));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Ping),
                    static_cast<int>(got.command));

  control::NodeStatus st;
  st.node = 3;
  st.state = 2;        // ARMED
  st.battery_dV = 39;  // 3.9 V
  st.time_q = 3;       // GNSS
  std::uint8_t reply[control::kWireSize];
  const std::size_t rn = node.buildPingReply(got.sequence, st, reply, sizeof reply);

  TEST_ASSERT_TRUE(m.onReply(reply, rn));
  TEST_ASSERT_TRUE(m.slot(3).seen);
  TEST_ASSERT_EQUAL_UINT8(2, m.slot(3).state);
  TEST_ASSERT_EQUAL_UINT8(39, m.slot(3).battery_dV);
  TEST_ASSERT_EQUAL_UINT8(3, m.slot(3).time_q);
  TEST_ASSERT_EQUAL_UINT8(1, m.seenCount());
}

// --- two nodes agree on beacon time -----------------------------------------

void test_two_nodes_agree_on_beacon_time() {
  // Each node disciplines its own Timebase from the SAME 1 Hz beacon stream, but
  // with a different crystal error. They should report the same UTC for the same
  // physical instant to well under a millisecond.
  Timebase a;  // default beacon config from config.h
  Timebase b;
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
    const double ua = a.toUtc(tickA(t));
    const double ub = b.toUtc(tickB(t));
    const double d = std::fabs(ua - ub);
    if (d > worst) worst = d;
  }
  std::printf("two-node beacon agreement worst-case = %.1f us\n", worst * 1e6);
  TEST_ASSERT_TRUE(worst < 1.0e-3);  // agree within 1 ms (stated figure)
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_crc16_ccitt_false_vector);
  RUN_TEST(test_encode_decode_roundtrip);
  RUN_TEST(test_bad_magic_and_crc_rejected);
  RUN_TEST(test_status_pack_roundtrip);
  RUN_TEST(test_nodelink_accepts_new_rejects_repeated_sequence);
  RUN_TEST(test_nodelink_rejects_stale_sequence);
  RUN_TEST(test_corrupted_stream_never_arms);
  RUN_TEST(test_arm_under_30pct_loss_arms_all_nodes);
  RUN_TEST(test_ping_reply_updates_rollcall);
  RUN_TEST(test_two_nodes_agree_on_beacon_time);
  return UNITY_END();
}
