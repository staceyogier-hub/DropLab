// ADIS ADR firmware — core/control_packet.h
//
// On-wire layout of the 915 MHz LoRa CONTROL packet (arm / trigger / sync /
// ping / ping-reply). Control only — sensor data is NEVER transmitted (Rule 1).
//
// !!! UNVERIFIED — RECONSTRUCTED LAYOUT !!!  (Rule 10 / Rule 11)
// The authoritative packet is fixed in the original SyncMaster.ino, which was
// lost and not re-provided. This layout is RECONSTRUCTED from the operator's
// field description — "a fixed 14-byte packet: a magic byte 0xAD, a command, a
// sequence, an epoch, and a CRC-16". The field WIDTHS, byte ORDER (little-endian
// here), the CRC-16 VARIANT (CCITT-FALSE: poly 0x1021, init 0xFFFF, no refl/no
// xorout — check("123456789")=0x29B1), and the ping-reply payload packing are
// our choices and MUST be reconciled byte-for-byte against the real
// SyncMaster.ino before interop with any pre-existing unit. Both ends in THIS
// repo use exactly this definition, so they interoperate with each other.
//
//   off size field       notes
//    0   1   magic        0xAD
//    1   1   command      Command enum
//    2   2   sequence     u16 LE, one monotonic counter on the Sync Master
//    4   8   epoch        u64 LE; Sync: UTC seconds. PingReply: packed status.
//   12   2   crc16        u16 LE, CRC-16/CCITT-FALSE over bytes [0,12)
//   = 14 bytes

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {
namespace control {

constexpr std::uint8_t kMagic = 0xAD;
constexpr std::size_t kWireSize = 14;

enum class Command : std::uint8_t {
  Arm = 1,
  Trigger = 2,
  Sync = 3,
  Ping = 4,
  PingReply = 5,  // node -> Sync Master, in answer to a Ping
};

struct Packet {
  Command command = Command::Ping;
  std::uint16_t sequence = 0;
  std::uint64_t epoch = 0;  // Sync: UTC seconds; PingReply: packStatus(); else 0
};

// A node's health, packed into the 8-byte `epoch` field of a ping reply. This
// is node TELEMETRY (identity + housekeeping), not airdrop sensor data, so it
// does not breach Rule 1.
struct NodeStatus {
  std::uint8_t node = 0;        // expected-node index (0..kExpectedNodeCount-1)
  std::uint8_t state = 0;       // NodeState
  std::uint8_t battery_dV = 0;  // pack voltage in tenths of a volt (volts*10)
  std::uint8_t time_q = 0;      // Timebase::Source / quality (0..3)
};

std::uint64_t packStatus(const NodeStatus& s);
NodeStatus unpackStatus(std::uint64_t epoch);

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF). UNVERIFIED variant (see banner).
std::uint16_t crc16(const std::uint8_t* data, std::size_t len);

// Encode `p` into `out` (>= kWireSize). Returns bytes written, or 0 if too small.
std::size_t encode(const Packet& p, std::uint8_t* out, std::size_t out_cap);

// Decode `in`. Returns true only for a frame with the right magic, a valid
// CRC-16 and a known command. Does NOT deduplicate (see core/radio_link.h).
bool decode(const std::uint8_t* in, std::size_t in_len, Packet& out);

}  // namespace control
}  // namespace adis
