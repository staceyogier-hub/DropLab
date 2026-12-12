// ADIS ADR firmware — core/radio_link.cpp
#include "core/radio_link.h"

#include <cstring>

namespace adis {

int expectedNodeIndex(const char* id) {
  if (!id) return -1;
  for (std::uint8_t i = 0; i < config::kExpectedNodeCount; ++i) {
    if (std::strncmp(id, config::kExpectedNodeIds[i], control::kNodeIdLen) == 0 &&
        // require equal length so a shorter id is not accepted as a prefix of a
        // longer one (e.g. "PLT-F" would not match "PLT-FL")
        std::strlen(id) == std::strlen(config::kExpectedNodeIds[i])) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

std::uint32_t replySlotOffsetMs(int expected_index) {
  if (expected_index < 0) return 0;
  return static_cast<std::uint32_t>(expected_index) * config::kReplySlotMs;
}

bool rollCallReplyPlan(const char* id, std::uint32_t* slot_ms) {
  const int idx = expectedNodeIndex(id);  // null, empty and unrostered -> -1
  if (idx < 0) return false;               // silent until provisioned
  if (slot_ms) *slot_ms = replySlotOffsetMs(idx);
  return true;
}

// --- NodeLink ---------------------------------------------------------------
bool NodeLink::onFrame(const std::uint8_t* buf, std::size_t len,
                       control::Packet& pkt) {
  control::Packet p;
  if (!control::decode(buf, len, p)) return false;  // wrong magic / bad CRC
  if (have_last_) {
    // Strictly increasing with 16-bit wrap: a duplicate or stale sequence is a
    // signed difference <= 0 and is ignored (the master's repeats land here).
    const std::int16_t diff =
        static_cast<std::int16_t>(p.sequence - last_seq_);
    if (diff <= 0) return false;
  }
  last_seq_ = p.sequence;
  have_last_ = true;
  pkt = p;
  return true;
}

std::size_t NodeLink::buildReply(const control::NodeReply& r, std::uint8_t* out,
                                 std::size_t out_cap) const {
  return control::encodeReply(r, out, out_cap);
}

// --- MasterLink -------------------------------------------------------------
std::size_t MasterLink::build(control::Command cmd, std::uint16_t seq,
                              double epoch, std::uint8_t* out, std::size_t cap) {
  if (tx_inhibit_) return 0;  // radio off: nothing leaves
  const bool timing_cmd = (cmd == control::Command::Sync ||
                           cmd == control::Command::Arm ||
                           cmd == control::Command::Trigger);
  if (timing_cmd && !time_valid_) return 0;  // no beacon / no arm without UTC
  control::Packet p;
  p.command = cmd;
  p.sequence = seq;
  p.epoch = epoch;
  return control::encode(p, out, cap);
}

std::size_t MasterLink::buildArm(std::uint16_t seq, double epoch,
                                 std::uint8_t* out, std::size_t cap) {
  return build(control::Command::Arm, seq, epoch, out, cap);
}
std::size_t MasterLink::buildTrigger(std::uint16_t seq, double epoch,
                                     std::uint8_t* out, std::size_t cap) {
  return build(control::Command::Trigger, seq, epoch, out, cap);
}
std::size_t MasterLink::buildSync(std::uint16_t seq, double epoch,
                                  std::uint8_t* out, std::size_t cap) {
  return build(control::Command::Sync, seq, epoch, out, cap);
}
std::size_t MasterLink::buildPing(std::uint16_t seq, double epoch,
                                  std::uint8_t* out, std::size_t cap) {
  return build(control::Command::Ping, seq, epoch, out, cap);
}
std::size_t MasterLink::buildDisarm(std::uint16_t seq, double epoch,
                                    std::uint8_t* out, std::size_t cap) {
  return build(control::Command::Disarm, seq, epoch, out, cap);
}

bool MasterLink::onReply(const std::uint8_t* in, std::size_t len,
                         std::uint32_t now_ms) {
  control::NodeReply r;
  if (!control::decodeReply(in, len, r)) return false;
  const int idx = expectedNodeIndex(r.node_id);
  if (idx < 0 || idx >= static_cast<int>(expected_)) return false;
  Slot& s = slots_[idx];
  s.seen = true;
  std::memcpy(s.node_id, r.node_id, control::kNodeIdLen + 1);
  s.state = r.state;
  s.battery_dV = r.battery_dV;
  s.time_source = r.time_source;
  s.time_err_us = r.time_err_us;
  s.overrun_count = r.overrun_count;
  s.last_heard_ms = now_ms;
  return true;
}

const char* MasterLink::expectedId(std::uint8_t i) const {
  return i < config::kExpectedNodeCount ? config::kExpectedNodeIds[i] : "";
}

const MasterLink::Slot& MasterLink::slot(std::uint8_t i) const {
  static const Slot kNone{};
  return i < kMaxNodes ? slots_[i] : kNone;
}

std::uint8_t MasterLink::seenCount() const {
  std::uint8_t n = 0;
  for (std::uint8_t i = 0; i < expected_; ++i)
    if (slots_[i].seen) ++n;
  return n;
}

void MasterLink::resetRollCall() {
  for (std::uint8_t i = 0; i < kMaxNodes; ++i) slots_[i] = Slot{};
}

}  // namespace adis
