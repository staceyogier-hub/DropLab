// ADIS ADR firmware — core/radio_link.h
//
// Link-layer logic for the 915 MHz LoRa CONTROL link, both ends, independent of
// the radio hardware so it is host-unit-tested against a simulated lossy /
// corrupting channel (Rule 9). The RFM95W driver only hands raw frames to/from
// these classes.
//
//   NodeLink   (ADR node): accepts a command frame only if it has the right
//              magic, a valid CRC-16 AND a NEW sequence (strictly increasing,
//              16-bit wrap), so a corrupted, duplicate or replayed frame is
//              ignored — this is what makes the master's 3x repeat safe (the
//              node acts on the first copy and ignores the other two). Builds the
//              0xAE reply carrying this node's identity + housekeeping.
//   MasterLink (Sync Master): one monotonic sequence counter; a command is built
//              once with a fixed seq and transmitted 3x (same bytes) so one lost
//              packet does not matter. Transmission is gated: nothing is built
//              while transmit is inhibited, and SYNC/ARM/TRIGGER are refused
//              until UTC is valid (Rule: no beacon / no arm without time). Keeps
//              a roll-call of the expected nodes, matched by node-id.

#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"
#include "core/control_packet.h"

namespace adis {

// --- roll-call slot assignment (shared by both ends) ---
// Index of `id` in config::kExpectedNodeIds, or -1 if it is not an expected
// node. The reply time slot is derived from this index so the expected nodes
// never collide.
int expectedNodeIndex(const char* id);
std::uint32_t replySlotOffsetMs(int expected_index);

// Decide whether a node answers the Sync Master roll-call, and in which slot.
// A node answers ONLY when `id` is one of the fixed roster entries
// (config::kExpectedNodeIds). An un-provisioned node (null/empty id) or one
// whose id is not in the roster stays SILENT (returns false) rather than reply
// under another node's identity or collide in slot 0 — either of which would
// inject a false/duplicate "present" into the master's roll-call. On a match,
// writes the reply time offset to *slot_ms (when non-null) and returns true.
// (Owner decision 2026-12-12: silent until provisioned. Receive is never gated,
// so a silent node still logs; the master shows it as non-answering.)
bool rollCallReplyPlan(const char* id, std::uint32_t* slot_ms);

class NodeLink {
 public:
  // Process a received COMMAND frame (0xAD). Returns true and fills `pkt` only if
  // it is well-formed (magic + CRC-16) AND its sequence is newer than the last
  // accepted one. Bad-CRC, wrong-magic and duplicate/stale frames return false.
  // RECEIVE is NEVER gated by the transmit inhibit: a node must keep hearing the
  // master (arm/trigger/sync/disarm) even while its own transmitter is off.
  bool onFrame(const std::uint8_t* buf, std::size_t len, control::Packet& pkt);

  // Build this node's 0xAE reply (identity + housekeeping) into `out`. This only
  // SERIALISES; it does not transmit and is not gated by the inhibit (so the node
  // may prepare a reply while still inhibited). The actual send is transmit().
  std::size_t buildReply(const control::NodeReply& r, std::uint8_t* out,
                         std::size_t out_cap) const;

  // --- node transmit inhibit (safety: silent in / near aircraft) ---
  // The node powers up INHIBITED (transmitter off) and stays silent until it is
  // explicitly enabled. main.cpp restores the stored inhibit from EEPROM at boot
  // (so a watchdog restart does not clear it) and lifts it only once a VALID
  // master command has been heard (proof the master's radio is on, i.e. the
  // operator is clear of the aircraft). RECEIVE is unaffected (see onFrame).
  void setTransmitInhibit(bool on) { tx_inhibit_ = on; }
  bool transmitInhibited() const { return tx_inhibit_; }

  // THE single node transmit choke: every node transmission passes through here,
  // and the inhibit flag is checked HERE. Hands `frame` to the radio HAL ONLY
  // when transmit is not inhibited (and the frame is non-empty); returns true iff
  // the frame was actually sent. Templated on the radio so core/ keeps no HAL
  // dependency; `Radio` only needs `bool send(const uint8_t*, size_t)` (hal::IRadio
  // and the test fake both satisfy it). While inhibited NOTHING reaches the HAL.
  template <class Radio>
  bool transmit(Radio& radio, const std::uint8_t* frame, std::size_t len) const {
    if (tx_inhibit_) return false;  // inhibited: no byte reaches the radio HAL
    if (frame == nullptr || len == 0) return false;
    return radio.send(frame, len);
  }

  bool haveSeen() const { return have_last_; }
  std::uint16_t lastSequence() const { return last_seq_; }
  void reset() {
    have_last_ = false;
    last_seq_ = 0;
  }

 private:
  bool have_last_ = false;
  std::uint16_t last_seq_ = 0;
  bool tx_inhibit_ = true;  // power-up default: INHIBITED (transmitter off)
};

class MasterLink {
 public:
  static constexpr std::uint8_t kMaxNodes = 32;

  explicit MasterLink(std::uint8_t expected = config::kExpectedNodeCount)
      : expected_(expected > kMaxNodes ? kMaxNodes : expected) {}

  // Allocate a fresh sequence for a NEW command (first command is sequence 1).
  // A command sent 3x reuses ONE allocated sequence (build once, send the bytes
  // three times) so the node's dedup drops the repeats.
  std::uint16_t nextSequence() { return ++seq_; }
  std::uint16_t lastSequence() const { return seq_; }

  // Safety gates. While transmit is inhibited every build returns 0 (nothing
  // leaves the radio). While UTC is not valid, SYNC/ARM/TRIGGER return 0 (no
  // beacon, no arm without time); PING and DISARM are always allowed.
  void setTransmitInhibit(bool on) { tx_inhibit_ = on; }
  bool transmitInhibited() const { return tx_inhibit_; }
  void setTimeValid(bool valid) { time_valid_ = valid; }
  bool timeValid() const { return time_valid_; }

  // Each stamps `epoch` (master UTC seconds at transmit). Return bytes written,
  // or 0 if gated off / the buffer is too small.
  std::size_t buildArm(std::uint16_t seq, double epoch, std::uint8_t* out,
                       std::size_t cap);
  std::size_t buildTrigger(std::uint16_t seq, double epoch, std::uint8_t* out,
                           std::size_t cap);
  std::size_t buildSync(std::uint16_t seq, double epoch, std::uint8_t* out,
                        std::size_t cap);
  std::size_t buildPing(std::uint16_t seq, double epoch, std::uint8_t* out,
                        std::size_t cap);
  std::size_t buildDisarm(std::uint16_t seq, double epoch, std::uint8_t* out,
                          std::size_t cap);

  // Update the roll-call from a received 0xAE reply. Returns true if it matched
  // an expected node (by node-id). `now_ms` is recorded as last-heard.
  bool onReply(const std::uint8_t* in, std::size_t len, std::uint32_t now_ms = 0);

  struct Slot {
    bool seen = false;
    char node_id[control::kNodeIdLen + 1] = {0};
    std::uint8_t state = 0;
    std::uint8_t battery_dV = 0;
    std::uint8_t time_source = 0;
    std::uint32_t time_err_us = 0;
    std::uint32_t overrun_count = 0;
    std::uint32_t last_heard_ms = 0;
  };

  std::uint8_t expected() const { return expected_; }
  // Set how many of config::kExpectedNodeIds must answer (the `expect` console
  // command). Clamped to [0, kExpectedNodeCount]; roll-call matching and
  // seenCount()/allExpectedSeen() all honour the new count immediately.
  void setExpected(std::uint8_t n) {
    const std::uint8_t cap = config::kExpectedNodeCount < kMaxNodes
                                 ? config::kExpectedNodeCount
                                 : kMaxNodes;
    expected_ = n > cap ? cap : n;
  }
  const char* expectedId(std::uint8_t i) const;   // from config::kExpectedNodeIds
  const Slot& slot(std::uint8_t i) const;
  std::uint8_t seenCount() const;
  bool allExpectedSeen() const { return seenCount() == expected_; }
  void resetRollCall();

 private:
  std::size_t build(control::Command cmd, std::uint16_t seq, double epoch,
                    std::uint8_t* out, std::size_t cap);

  std::uint16_t seq_ = 0;
  std::uint8_t expected_;
  bool tx_inhibit_ = false;
  bool time_valid_ = false;
  Slot slots_[kMaxNodes];
};

}  // namespace adis
