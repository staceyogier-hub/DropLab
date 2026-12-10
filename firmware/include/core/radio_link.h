// ADIS ADR firmware — core/radio_link.h
//
// Link-layer logic for the 915 MHz LoRa CONTROL link, both ends, independent of
// the radio hardware so it is host-unit-tested against a simulated lossy /
// corrupting channel (Rule 9). The RFM95W driver (drivers/) only has to hand
// raw frames to/from these classes.
//
//   NodeLink   (ADR node): accepts a frame only if it has the right magic, a
//              valid CRC-16 AND a NEW sequence number (strictly increasing, with
//              16-bit wrap), so a corrupted frame or a duplicate/replayed
//              sequence is ignored (never arms or triggers). Builds ping replies
//              carrying this node's status.
//   MasterLink (Sync Master): one monotonic sequence counter for every frame it
//              originates (each 1 Hz beacon, each arm/trigger/ping gets a fresh
//              sequence; a RETRANSMIT of the same command reuses its bytes, so
//              the node sees a duplicate sequence and ignores the copy). Keeps a
//              roll-call of the expected nodes, updated from ping replies.

#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"
#include "core/control_packet.h"

namespace adis {

class NodeLink {
 public:
  // Process a received frame. Returns true and fills `pkt` only if the frame is
  // well-formed (magic + CRC-16) AND its sequence is newer than the last
  // accepted one. Bad-CRC, wrong-magic and duplicate/stale-sequence frames
  // return false and change nothing.
  bool onFrame(const std::uint8_t* buf, std::size_t len, control::Packet& pkt);

  // Build a ping reply that echoes the ping's sequence and carries `st`.
  std::size_t buildPingReply(std::uint16_t ping_seq,
                             const control::NodeStatus& st, std::uint8_t* out,
                             std::size_t out_cap) const;

  bool haveSeen() const { return have_last_; }
  std::uint16_t lastSequence() const { return last_seq_; }
  void reset() {
    have_last_ = false;
    last_seq_ = 0;
  }

 private:
  bool have_last_ = false;
  std::uint16_t last_seq_ = 0;
};

class MasterLink {
 public:
  static constexpr std::uint8_t kMaxNodes = 32;

  explicit MasterLink(std::uint8_t expected = config::kExpectedNodeCount)
      : expected_(expected > kMaxNodes ? kMaxNodes : expected) {}

  // Allocate a fresh sequence for a NEW command (first command is sequence 1).
  std::uint16_t nextSequence() { return ++seq_; }
  std::uint16_t lastSequence() const { return seq_; }

  std::size_t buildArm(std::uint8_t* out, std::size_t cap);
  std::size_t buildTrigger(std::uint64_t epoch, std::uint8_t* out,
                           std::size_t cap);
  std::size_t buildSync(std::uint64_t utc_second, std::uint8_t* out,
                        std::size_t cap);
  std::size_t buildPing(std::uint8_t* out, std::size_t cap);

  // Update the roll-call from a received PingReply frame. Returns true if it was
  // a valid reply for an expected node.
  bool onReply(const std::uint8_t* in, std::size_t len);

  struct Slot {
    bool seen = false;
    std::uint8_t state = 0;
    std::uint8_t battery_dV = 0;
    std::uint8_t time_q = 0;
  };

  std::uint8_t expected() const { return expected_; }
  const Slot& slot(std::uint8_t i) const;
  std::uint8_t seenCount() const;
  void resetRollCall();

 private:
  std::uint16_t seq_ = 0;
  std::uint8_t expected_;
  Slot slots_[kMaxNodes];
};

}  // namespace adis
