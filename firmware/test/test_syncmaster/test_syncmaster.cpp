// Host unit tests for the Sync Master application logic (core/master_app.h),
// driven entirely through its ports with fakes — no radio, OLED or SD. Covers the
// arm/trigger safety rules, the 3x same-sequence repeat, transmit inhibit, the
// no-TX-before-UTC gate, the roll-call-blocks-arm rule + logged override, the
// event log, the 4-line display + fault invert, and the `expect` command.
#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "config.h"
#include "core/control_packet.h"
#include "core/master_app.h"
#include "core/radio_link.h"

using namespace adis;

namespace {

struct Frame {
  std::uint8_t b[32];
  std::size_t n;
};

class FakeTx : public IFrameTx {
 public:
  std::vector<Frame> frames;
  void send(const std::uint8_t* buf, std::size_t len) override {
    Frame f;
    f.n = len < sizeof f.b ? len : sizeof f.b;
    std::memcpy(f.b, buf, f.n);
    frames.push_back(f);
  }
  void clear() { frames.clear(); }
  std::size_t count() const { return frames.size(); }
};

class FakeEvents : public IEventSink {
 public:
  std::vector<std::string> lines;
  void append(const char* line) override { lines.emplace_back(line); }
  bool contains(const char* sub) const {
    for (const auto& l : lines)
      if (l.find(sub) != std::string::npos) return true;
    return false;
  }
  void clear() { lines.clear(); }
};

class FakeOut : public IConsoleOut {
 public:
  std::vector<std::string> lines;
  void line(const char* text) override { lines.emplace_back(text); }
  bool contains(const char* sub) const {
    for (const auto& l : lines)
      if (l.find(sub) != std::string::npos) return true;
    return false;
  }
  void clear() { lines.clear(); }
};

MasterController::Status okStatus(double utc = 1000.0) {
  MasterController::Status s;
  s.utc = utc;
  s.time_valid = true;
  s.card_ready = true;
  s.radio_hw_ready = true;
  s.battery_v = 12.4f;
  s.time_source = 3;
  return s;
}

// Feed `n` node replies (expected ids 0..n-1) into the roll-call.
void feedReplies(MasterController& app, std::uint8_t n) {
  NodeLink node;
  for (std::uint8_t i = 0; i < n; ++i) {
    control::NodeReply r;
    std::snprintf(r.node_id, sizeof r.node_id, "%s", config::kExpectedNodeIds[i]);
    r.state = 1;
    r.battery_dV = 40;
    r.time_source = 3;
    std::uint8_t buf[control::kReplyWireSize];
    const std::size_t len = node.buildReply(r, buf, sizeof buf);
    app.recvReply(buf, len, 1000 + i);
  }
}

}  // namespace

void setUp() {}
void tearDown() {}

// Boot safe: IDLE + radio inhibited; no command leaves until `radio on`.
void test_boot_safe_radio_off() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.bootSafe();
  TEST_ASSERT_FALSE(app.radioOn());
  TEST_ASSERT_FALSE(app.armed());
  app.tick(okStatus(), 0);
  feedReplies(app, config::kExpectedNodeCount);
  tx.clear();
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_EQUAL_UINT(0, tx.count());       // gated by inhibit
  TEST_ASSERT_FALSE(app.armed());
}

// No arm before UTC is valid.
void test_no_arm_before_utc() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  MasterController::Status s;  // time_valid defaults false
  s.card_ready = true;
  app.tick(s, 0);
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_EQUAL_UINT(0, tx.count());
  TEST_ASSERT_FALSE(app.armed());
  TEST_ASSERT_TRUE(ev.contains("ARM-REFUSED"));
}

// A silent node blocks arming; an override arms and logs the reason.
void test_silent_node_blocks_arm_override_logs() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 3", out);
  feedReplies(app, 2);  // only 2 of 3 answer
  tx.clear();
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_FALSE(app.armed());
  TEST_ASSERT_EQUAL_UINT(0, tx.count());

  ev.clear();
  tx.clear();
  app.onConsoleLine("arm override cleared by RSO", out);
  TEST_ASSERT_TRUE(app.armed());
  TEST_ASSERT_EQUAL_UINT(config::kCommandRepeats, tx.count());
  TEST_ASSERT_TRUE(ev.contains("cleared by RSO"));
}

// Clean arm when all expected nodes are present: 3 copies, one shared sequence.
void test_arm_three_copies_same_sequence() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 2", out);
  feedReplies(app, 2);
  tx.clear();
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_TRUE(app.armed());
  TEST_ASSERT_EQUAL_UINT(config::kCommandRepeats, tx.count());
  control::Packet p0;
  TEST_ASSERT_TRUE(control::decode(tx.frames[0].b, tx.frames[0].n, p0));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Arm),
                    static_cast<int>(p0.command));
  for (std::size_t i = 1; i < tx.count(); ++i) {
    control::Packet p;
    TEST_ASSERT_TRUE(control::decode(tx.frames[i].b, tx.frames[i].n, p));
    TEST_ASSERT_EQUAL_UINT16(p0.sequence, p.sequence);  // same seq across repeats
  }
}

// Trigger refused unless armed; accepted once armed.
void test_trigger_only_when_armed() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("trigger", out);
  TEST_ASSERT_EQUAL_UINT(0, tx.count());
  TEST_ASSERT_FALSE(app.triggered());

  app.onConsoleLine("expect 1", out);
  feedReplies(app, 1);
  app.onConsoleLine("arm confirm", out);
  tx.clear();
  app.onConsoleLine("trigger", out);
  TEST_ASSERT_TRUE(app.triggered());
  TEST_ASSERT_EQUAL_UINT(config::kCommandRepeats, tx.count());
  control::Packet p;
  TEST_ASSERT_TRUE(control::decode(tx.frames[0].b, tx.frames[0].n, p));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Trigger),
                    static_cast<int>(p.command));
}

// Arm by holding the ARM button for kArmHoldMs; trigger by a TRIGGER-button edge.
void test_button_hold_arms_and_triggers() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 1", out);
  feedReplies(app, 1);
  tx.clear();
  app.onButtons(true, false, 10000, out);                       // press
  TEST_ASSERT_FALSE(app.armed());
  app.onButtons(true, false, 10000 + config::kArmHoldMs, out);  // held 1s
  TEST_ASSERT_TRUE(app.armed());
  tx.clear();
  app.onButtons(false, true, 12000, out);  // trigger button edge while armed
  TEST_ASSERT_TRUE(app.triggered());
  TEST_ASSERT_EQUAL_UINT(config::kCommandRepeats, tx.count());
}

// Transmit inhibit: nothing leaves while off; the display shows RADIO OFF.
void test_transmit_inhibit_blocks_all() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 1", out);
  feedReplies(app, 1);
  app.onConsoleLine("radio off", out);
  TEST_ASSERT_FALSE(app.radioOn());
  tx.clear();
  app.onConsoleLine("arm confirm", out);
  app.onConsoleLine("ping", out);
  app.serviceBeacon(100000);
  TEST_ASSERT_EQUAL_UINT(0, tx.count());  // zero packets leave while inhibited
  DisplayModel m;
  app.renderDisplay(m);
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[3], "RADIO OFF"));

  app.onConsoleLine("radio on", out);
  tx.clear();
  app.onConsoleLine("ping", out);
  TEST_ASSERT_EQUAL_UINT(1, tx.count());  // ping flows again once re-enabled
}

// Both-button hold toggles the transmit inhibit (the in-aircraft RADIO OFF).
void test_both_button_hold_toggles_radio() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  TEST_ASSERT_TRUE(app.radioOn());
  app.onButtons(true, true, 5000, out);
  app.onButtons(true, true, 5000 + config::kInhibitHoldMs, out);
  TEST_ASSERT_FALSE(app.radioOn());
}

// Disarm goes to IDLE and sends 3 copies when the radio is on.
void test_disarm() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 1", out);
  feedReplies(app, 1);
  app.onConsoleLine("arm confirm", out);
  tx.clear();
  app.onConsoleLine("disarm", out);
  TEST_ASSERT_FALSE(app.armed());
  TEST_ASSERT_EQUAL_UINT(config::kCommandRepeats, tx.count());
  control::Packet p;
  TEST_ASSERT_TRUE(control::decode(tx.frames[0].b, tx.frames[0].n, p));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Disarm),
                    static_cast<int>(p.command));
}

// The 1 Hz beacon is a Sync command once per period, only with UTC + radio on.
void test_beacon_period_and_sync_command() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.serviceBeacon(0);  // first call near t=0: last_beacon_ms_=0 -> may send once
  tx.clear();
  app.serviceBeacon(500);  // < period -> nothing
  TEST_ASSERT_EQUAL_UINT(0, tx.count());
  app.serviceBeacon(config::kLoraBeaconPeriodMs + 600);  // >= period -> one beacon
  TEST_ASSERT_EQUAL_UINT(1, tx.count());
  control::Packet p;
  TEST_ASSERT_TRUE(control::decode(tx.frames[0].b, tx.frames[0].n, p));
  TEST_ASSERT_EQUAL(static_cast<int>(control::Command::Sync),
                    static_cast<int>(p.command));
}

// Event log records ping, reply-heard, arm, and GNSS loss with a UTC time.
void test_event_log_records() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 1", out);
  app.onConsoleLine("ping", out);
  feedReplies(app, 1);  // logs REPLY PLT-FL (roll-call index 0)
  app.onConsoleLine("arm confirm", out);
  MasterController::Status lost = okStatus();
  lost.time_valid = false;
  app.tick(lost, 1);  // GNSS time lost
  TEST_ASSERT_TRUE(ev.contains("PING"));
  TEST_ASSERT_TRUE(ev.contains("REPLY PLT-FL"));
  TEST_ASSERT_TRUE(ev.contains("ARM"));
  TEST_ASSERT_TRUE(ev.contains("GNSS"));
  TEST_ASSERT_TRUE(ev.contains("t="));  // each line carries a UTC time
}

// Display: 4 informative lines; inverts on a fault, upright when healthy.
void test_display_lines_and_fault_invert() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(3723.0), 0);  // 01:02:03Z
  DisplayModel m;
  app.renderDisplay(m);
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[0], "IDLE"));
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[0], "01:02:03Z"));
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[1], "GNSS"));
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[2], "NODES"));
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[3], "BAT"));
  TEST_ASSERT_FALSE(m.invert);  // all healthy

  MasterController::Status bad = okStatus();
  bad.time_valid = false;  // fault
  app.tick(bad, 1);
  app.renderDisplay(m);
  TEST_ASSERT_TRUE(m.invert);
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[1], "NO-FIX"));
}

// A corrupt/oversized satellite count must not be written past the end of the
// OLED field or chopped mid-number; it is clamped to a bounded 2-digit range.
// Without the clamp in renderDisplay(), snprintf("sat=%d", 1234567890) overflows
// the 21-column line and is truncated to "GNSS LOCK sat=1234567" (no "sat=99").
void test_display_satellite_count_is_bounded() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  MasterController app(link, tx, ev);
  MasterController::Status s = okStatus(3723.0);
  s.satellites = 1234567890;  // garbage: far beyond any real GNSS fix
  app.tick(s, 0);
  DisplayModel m;
  app.renderDisplay(m);
  // Stays inside the buffer, shows the "GNSS LOCK sat=" field, and is clamped
  // to a bounded 2-digit value rather than a truncated giant number.
  TEST_ASSERT_TRUE(std::strlen(m.line[1]) < DisplayModel::kCols);
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[1], "GNSS LOCK sat="));
  TEST_ASSERT_NOT_NULL(std::strstr(m.line[1], "sat=99"));
}

// `expect <n>` changes how many nodes must answer before arming is allowed.
void test_expect_sets_required_count() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 4", out);
  TEST_ASSERT_EQUAL_UINT8(4, link.expected());
  feedReplies(app, 4);
  TEST_ASSERT_TRUE(link.allExpectedSeen());
  tx.clear();
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_TRUE(app.armed());
}

// Roll-call: a PARTIAL answer must (a) show exactly which expected nodes have
// not answered, and (b) never let the console arm ("all armed") — only a logged
// override gets past a silent node. Here nodes 0,1,3 of an expected 5 answer, so
// 2 and 4 are missing (a gap, not just a short prefix).
void test_rollcall_lists_missing_nodes_and_blocks_all_armed() {
  MasterLink link;
  FakeTx tx;
  FakeEvents ev;
  FakeOut out;
  MasterController app(link, tx, ev);
  app.tick(okStatus(), 0);
  app.onConsoleLine("expect 5", out);

  // Feed replies for indices 0, 1, 3 only (2 and 4 stay silent).
  NodeLink node;
  const std::uint8_t present[] = {0, 1, 3};
  for (std::uint8_t i : present) {
    control::NodeReply r;
    std::snprintf(r.node_id, sizeof r.node_id, "%s", config::kExpectedNodeIds[i]);
    r.state = 1;
    r.battery_dV = 40;
    r.time_source = 3;
    std::uint8_t buf[control::kReplyWireSize];
    const std::size_t len = node.buildReply(r, buf, sizeof buf);
    app.recvReply(buf, len, 1000 + i);
  }
  TEST_ASSERT_EQUAL_UINT8(3, link.seenCount());
  TEST_ASSERT_FALSE(link.allExpectedSeen());  // partial -> not all seen

  // `nodes` must show each present id as HEARD and each silent id as "-----".
  out.clear();
  app.onConsoleLine("nodes", out);
  auto lineFor = [&](const char* id) -> const std::string* {
    for (const auto& l : out.lines)
      if (l.find(id) != std::string::npos) return &l;
    return nullptr;
  };
  const std::string* l1 = lineFor("PLT-FL");  // index 0, present
  const std::string* l3 = lineFor("PLT-RL");  // index 2, silent
  const std::string* l5 = lineFor("LOAD-FL");  // index 4, silent
  TEST_ASSERT_NOT_NULL(l1);
  TEST_ASSERT_NOT_NULL(l3);
  TEST_ASSERT_NOT_NULL(l5);
  TEST_ASSERT_TRUE(l1->find("HEARD") != std::string::npos);   // answered
  TEST_ASSERT_TRUE(l3->find("-----") != std::string::npos);   // not answered
  TEST_ASSERT_TRUE(l5->find("-----") != std::string::npos);   // not answered

  // Arming on a partial roll-call is refused (never "all armed"); the refusal
  // names the shortfall.
  tx.clear();
  out.clear();
  app.onConsoleLine("arm confirm", out);
  TEST_ASSERT_FALSE(app.armed());
  TEST_ASSERT_EQUAL_UINT(0, tx.count());
  TEST_ASSERT_TRUE(out.contains("3/5"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_safe_radio_off);
  RUN_TEST(test_no_arm_before_utc);
  RUN_TEST(test_silent_node_blocks_arm_override_logs);
  RUN_TEST(test_arm_three_copies_same_sequence);
  RUN_TEST(test_trigger_only_when_armed);
  RUN_TEST(test_button_hold_arms_and_triggers);
  RUN_TEST(test_transmit_inhibit_blocks_all);
  RUN_TEST(test_both_button_hold_toggles_radio);
  RUN_TEST(test_disarm);
  RUN_TEST(test_beacon_period_and_sync_command);
  RUN_TEST(test_event_log_records);
  RUN_TEST(test_display_lines_and_fault_invert);
  RUN_TEST(test_display_satellite_count_is_bounded);
  RUN_TEST(test_expect_sets_required_count);
  RUN_TEST(test_rollcall_lists_missing_nodes_and_blocks_all_armed);
  return UNITY_END();
}
