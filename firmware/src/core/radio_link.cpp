// ADIS ADR firmware — core/radio_link.cpp
#include "core/radio_link.h"

namespace adis {

bool NodeLink::onFrame(const std::uint8_t* buf, std::size_t len,
                       control::Packet& pkt) {
  control::Packet p;
  if (!control::decode(buf, len, p)) return false;  // wrong magic / bad CRC
  if (have_last_) {
    // Strictly increasing with 16-bit wrap: a duplicate or stale sequence is a
    // signed difference <= 0 and is ignored (never re-processed).
    const std::int16_t diff =
        static_cast<std::int16_t>(p.sequence - last_seq_);
    if (diff <= 0) return false;
  }
  last_seq_ = p.sequence;
  have_last_ = true;
  pkt = p;
  return true;
}

std::size_t NodeLink::buildPingReply(std::uint16_t ping_seq,
                                     const control::NodeStatus& st,
                                     std::uint8_t* out,
                                     std::size_t out_cap) const {
  control::Packet p;
  p.command = control::Command::PingReply;
  p.sequence = ping_seq;  // echo the ping's sequence
  p.epoch = control::packStatus(st);
  return control::encode(p, out, out_cap);
}

std::size_t MasterLink::buildArm(std::uint8_t* out, std::size_t cap) {
  control::Packet p;
  p.command = control::Command::Arm;
  p.sequence = nextSequence();
  p.epoch = 0;
  return control::encode(p, out, cap);
}

std::size_t MasterLink::buildTrigger(std::uint64_t epoch, std::uint8_t* out,
                                     std::size_t cap) {
  control::Packet p;
  p.command = control::Command::Trigger;
  p.sequence = nextSequence();
  p.epoch = epoch;
  return control::encode(p, out, cap);
}

std::size_t MasterLink::buildSync(std::uint64_t utc_second, std::uint8_t* out,
                                  std::size_t cap) {
  control::Packet p;
  p.command = control::Command::Sync;
  p.sequence = nextSequence();
  p.epoch = utc_second;
  return control::encode(p, out, cap);
}

std::size_t MasterLink::buildPing(std::uint8_t* out, std::size_t cap) {
  control::Packet p;
  p.command = control::Command::Ping;
  p.sequence = nextSequence();
  p.epoch = 0;
  return control::encode(p, out, cap);
}

bool MasterLink::onReply(const std::uint8_t* in, std::size_t len) {
  control::Packet p;
  if (!control::decode(in, len, p)) return false;
  if (p.command != control::Command::PingReply) return false;
  const control::NodeStatus st = control::unpackStatus(p.epoch);
  if (st.node >= expected_ || st.node >= kMaxNodes) return false;
  slots_[st.node].seen = true;
  slots_[st.node].state = st.state;
  slots_[st.node].battery_dV = st.battery_dV;
  slots_[st.node].time_q = st.time_q;
  return true;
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
