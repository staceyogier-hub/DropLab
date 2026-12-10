// ADIS ADR firmware — core/control_packet.cpp
// 14-byte command packet matches the restored SyncMaster.ino byte-for-byte
// (Rule 10); the 22-byte node reply (0xAE) is defined in the header.
#include "core/control_packet.h"

#include <cstring>

namespace adis {
namespace control {
namespace {

inline void putU16(std::uint8_t* p, std::uint16_t v) {
  p[0] = static_cast<std::uint8_t>(v & 0xFF);
  p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}
inline void putU32(std::uint8_t* p, std::uint32_t v) {
  for (int i = 0; i < 4; ++i)
    p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
inline void putU64(std::uint8_t* p, std::uint64_t v) {
  for (int i = 0; i < 8; ++i)
    p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
inline std::uint16_t getU16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint32_t getU32(const std::uint8_t* p) {
  std::uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
  return v;
}
inline std::uint64_t getU64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return v;
}
// IEEE-754 double as 8 little-endian bytes (both the node and the master are
// little-endian; the explicit pack keeps the wire layout host-independent).
inline void putF64(std::uint8_t* p, double v) {
  std::uint64_t bits;
  std::memcpy(&bits, &v, 8);
  putU64(p, bits);
}
inline double getF64(const std::uint8_t* p) {
  std::uint64_t bits = getU64(p);
  double v;
  std::memcpy(&v, &bits, 8);
  return v;
}

}  // namespace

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
  putF64(out + 4, p.epoch);
  putU16(out + 12, crc16(out, 12));
  return kWireSize;
}

bool decode(const std::uint8_t* in, std::size_t in_len, Packet& out) {
  if (in_len < kWireSize) return false;
  if (in[0] != kMagic) return false;
  if (crc16(in, 12) != getU16(in + 12)) return false;
  if (!isCommand(in[1])) return false;
  out.command = static_cast<Command>(in[1]);
  out.sequence = getU16(in + 2);
  out.epoch = getF64(in + 4);
  return true;
}

std::size_t encodeReply(const NodeReply& r, std::uint8_t* out,
                        std::size_t out_cap) {
  if (out_cap < kReplyWireSize) return 0;
  std::memset(out, 0, kReplyWireSize);
  out[0] = kReplyMagic;
  // node_id: up to 8 bytes, zero-padded (not NUL-terminated on the wire).
  for (std::size_t i = 0; i < kNodeIdLen && r.node_id[i] != '\0'; ++i) {
    out[1 + i] = static_cast<std::uint8_t>(r.node_id[i]);
  }
  out[9] = r.state;
  out[10] = r.battery_dV;
  out[11] = r.time_source;
  putU32(out + 12, r.time_err_us);
  putU32(out + 16, r.overrun_count);
  putU16(out + 20, crc16(out, 20));
  return kReplyWireSize;
}

bool decodeReply(const std::uint8_t* in, std::size_t in_len, NodeReply& out) {
  if (in_len < kReplyWireSize) return false;
  if (in[0] != kReplyMagic) return false;
  if (crc16(in, 20) != getU16(in + 20)) return false;
  for (std::size_t i = 0; i < kNodeIdLen; ++i) {
    out.node_id[i] = static_cast<char>(in[1 + i]);
  }
  out.node_id[kNodeIdLen] = '\0';
  out.state = in[9];
  out.battery_dV = in[10];
  out.time_source = in[11];
  out.time_err_us = getU32(in + 12);
  out.overrun_count = getU32(in + 16);
  return true;
}

}  // namespace control
}  // namespace adis
