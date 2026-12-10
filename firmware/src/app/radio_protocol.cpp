// ADIS ADR firmware — app/radio_protocol.cpp
//
// UNVERIFIED PLACEHOLDER — see app/radio_protocol.h. Replace with the fixed
// SyncMaster.ino layout when restored (Rule 10).
#include "app/radio_protocol.h"

#include <cstring>

namespace adis {
namespace radio {

std::size_t encode(const hal::ControlPacket& p, std::uint8_t* out,
                   std::size_t out_cap) {
  if (out_cap < kWireSize) return 0;
  out[0] = static_cast<std::uint8_t>(p.type);
  std::memcpy(out + 1, &p.seq, sizeof(p.seq));  // 4 bytes, little-endian
  std::memcpy(out + 5, &p.utc, sizeof(p.utc));  // 8 bytes, little-endian
  return kWireSize;
}

bool decode(const std::uint8_t* in, std::size_t in_len, hal::ControlPacket& p) {
  if (in_len < kWireSize) return false;
  const std::uint8_t t = in[0];
  if (t > static_cast<std::uint8_t>(hal::ControlType::Ping)) return false;
  p.type = static_cast<hal::ControlType>(t);
  std::memcpy(&p.seq, in + 1, sizeof(p.seq));
  std::memcpy(&p.utc, in + 5, sizeof(p.utc));
  return true;
}

}  // namespace radio
}  // namespace adis
