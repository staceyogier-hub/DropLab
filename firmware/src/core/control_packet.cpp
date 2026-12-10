// ADIS ADR firmware — core/control_packet.cpp
// UNVERIFIED reconstructed layout — see core/control_packet.h (Rules 10/11).
#include "core/control_packet.h"

namespace adis {
namespace control {
namespace {

inline void putU16(std::uint8_t* p, std::uint16_t v) {
  p[0] = static_cast<std::uint8_t>(v & 0xFF);
  p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}
inline void putU64(std::uint8_t* p, std::uint64_t v) {
  for (int i = 0; i < 8; ++i)
    p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
inline std::uint16_t getU16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint64_t getU64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return v;
}

}  // namespace

std::uint64_t packStatus(const NodeStatus& s) {
  return static_cast<std::uint64_t>(s.node) |
         (static_cast<std::uint64_t>(s.state) << 8) |
         (static_cast<std::uint64_t>(s.battery_dV) << 16) |
         (static_cast<std::uint64_t>(s.time_q) << 24);
}

NodeStatus unpackStatus(std::uint64_t epoch) {
  NodeStatus s;
  s.node = static_cast<std::uint8_t>(epoch & 0xFF);
  s.state = static_cast<std::uint8_t>((epoch >> 8) & 0xFF);
  s.battery_dV = static_cast<std::uint8_t>((epoch >> 16) & 0xFF);
  s.time_q = static_cast<std::uint8_t>((epoch >> 24) & 0xFF);
  return s;
}

std::uint16_t crc16(const std::uint8_t* data, std::size_t len) {
  std::uint16_t crc = 0xFFFF;  // CRC-16/CCITT-FALSE
  for (std::size_t i = 0; i < len; ++i) {
    crc ^= static_cast<std::uint16_t>(data[i]) << 8;
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 0x8000) ? static_cast<std::uint16_t>((crc << 1) ^ 0x1021)
                           : static_cast<std::uint16_t>(crc << 1);
    }
  }
  return crc;
}

std::size_t encode(const Packet& p, std::uint8_t* out, std::size_t out_cap) {
  if (out_cap < kWireSize) return 0;
  out[0] = kMagic;
  out[1] = static_cast<std::uint8_t>(p.command);
  putU16(out + 2, p.sequence);
  putU64(out + 4, p.epoch);
  putU16(out + 12, crc16(out, 12));
  return kWireSize;
}

bool decode(const std::uint8_t* in, std::size_t in_len, Packet& out) {
  if (in_len < kWireSize) return false;
  if (in[0] != kMagic) return false;
  if (crc16(in, 12) != getU16(in + 12)) return false;
  const std::uint8_t c = in[1];
  if (c < static_cast<std::uint8_t>(Command::Arm) ||
      c > static_cast<std::uint8_t>(Command::PingReply)) {
    return false;
  }
  out.command = static_cast<Command>(c);
  out.sequence = getU16(in + 2);
  out.epoch = getU64(in + 4);
  return true;
}

}  // namespace control
}  // namespace adis
