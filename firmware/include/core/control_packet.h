// ADIS ADR firmware — core/control_packet.h
//
// On-wire layout of the 915 MHz LoRa CONTROL link, shared by the Sync Master and
// every ADR node. Control only — sensor data is NEVER transmitted (Rule 1).
//
// The 14-byte command packet is taken BYTE-FOR-BYTE from the restored reference
// SyncMaster.ino (Rule 10) — do not change it without changing both ends:
//
//   off size field     notes
//    0   1   magic      0xAD
//    1   1   command    ASCII char: 'A' arm, 'T' trigger, 'S' sync, 'P' ping,
//                       'D' disarm  (disarm is new — a new command VALUE, the
//                       layout is unchanged)
//    2   2   seq        uint16, little-endian, rolling counter on the master
//    4   8   epoch      IEEE-754 double, little-endian; master UTC seconds at
//                       transmit (stamped as late as possible before the send)
//   12   2   crc16      uint16 LE, CRC-16/CCITT-FALSE (init 0xFFFF, poly 0x1021,
//                       no reflize/xorout) over bytes [0,12). check("123456789")
//                       = 0x29B1
//   = 14 bytes
//
// The NODE REPLY packet (magic 0xAE) is NOT in the reference (which had no
// receive path); it is defined here and used by both ends for the PING roll-call.
// Its magic differs so a reply can never be mistaken for a command:
//
//   off size field          notes
//    0   1   magic           0xAE
//    1   8   node_id         8 ASCII chars, zero-padded (not NUL-terminated on wire)
//    9   1   state           NodeState
//   10   1   battery_dV      pack voltage in 0.1 V units (volts*10)
//   11   1   time_source     Timebase::Source / quality (0..3)
//   12   4   time_err_us     uint32 LE, estimated timebase error, microseconds
//   16   4   overrun_count   uint32 LE, dropped samples, never hidden (Rule 4)
//   20   2   crc16           uint16 LE, CRC-16/CCITT-FALSE over bytes [0,20)
//   = 22 bytes
//
// Framework-free and host-tested (test/test_radio): one side encodes, the other
// decodes, and a corrupted byte is rejected.

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {
namespace control {

constexpr std::uint8_t kMagic = 0xAD;        // command packet
constexpr std::size_t kWireSize = 14;

constexpr std::uint8_t kReplyMagic = 0xAE;   // node reply packet
constexpr std::size_t kReplyWireSize = 22;
constexpr std::size_t kNodeIdLen = 8;        // node-id field width on the wire

// Commands are ASCII bytes on the wire (SyncMaster.ino). Disarm ('D') is new.
enum class Command : std::uint8_t {
  Arm = 'A',
  Trigger = 'T',
  Sync = 'S',
  Ping = 'P',
  Disarm = 'D',
};

inline bool isCommand(std::uint8_t c) {
  return c == static_cast<std::uint8_t>(Command::Arm) ||
         c == static_cast<std::uint8_t>(Command::Trigger) ||
         c == static_cast<std::uint8_t>(Command::Sync) ||
         c == static_cast<std::uint8_t>(Command::Ping) ||
         c == static_cast<std::uint8_t>(Command::Disarm);
}

struct Packet {
  Command command = Command::Ping;
  std::uint16_t sequence = 0;
  double epoch = 0.0;  // master UTC seconds at transmit
};

// A node's identity + housekeeping (telemetry, not airdrop sensor data — Rule 1).
struct NodeReply {
  char node_id[kNodeIdLen + 1] = {0};  // up to 8 chars, NUL-terminated in RAM
  std::uint8_t state = 0;              // NodeState
  std::uint8_t battery_dV = 0;         // pack voltage * 10
  std::uint8_t time_source = 0;        // Timebase::Source
  std::uint32_t time_err_us = 0;       // estimated timebase error, microseconds
  std::uint32_t overrun_count = 0;     // dropped samples (Rule 4)
};

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection/xorout).
std::uint16_t crc16(const std::uint8_t* data, std::size_t len);

// --- command packet (0xAD) ---
std::size_t encode(const Packet& p, std::uint8_t* out, std::size_t out_cap);
// Returns true only for the right magic, a valid CRC-16 and a known command.
// Does NOT deduplicate (that is core/radio_link.h).
bool decode(const std::uint8_t* in, std::size_t in_len, Packet& out);

// --- node reply packet (0xAE) ---
std::size_t encodeReply(const NodeReply& r, std::uint8_t* out,
                        std::size_t out_cap);
bool decodeReply(const std::uint8_t* in, std::size_t in_len, NodeReply& out);

}  // namespace control
}  // namespace adis
