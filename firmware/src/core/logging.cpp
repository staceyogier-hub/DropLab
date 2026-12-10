// ADIS ADR firmware — core/logging.cpp
#include "core/logging.h"

#include <cstring>

namespace adis {

std::uint16_t crc16_ccitt(const std::uint8_t* data, std::size_t len,
                          std::uint16_t crc) {
  for (std::size_t i = 0; i < len; ++i) {
    crc ^= static_cast<std::uint16_t>(data[i]) << 8;
    for (int b = 0; b < 8; ++b) {
      if (crc & 0x8000) {
        crc = static_cast<std::uint16_t>((crc << 1) ^ 0x1021);
      } else {
        crc = static_cast<std::uint16_t>(crc << 1);
      }
    }
  }
  return crc;
}

std::size_t serialiseFileHeader(const FileHeader& h, std::uint8_t* out,
                                std::size_t out_cap) {
  if (out_cap < sizeof(FileHeader)) return 0;
  std::memcpy(out, &h, sizeof(FileHeader));
  return sizeof(FileHeader);
}

std::size_t frameRecord(RecordType type, const std::uint8_t* payload,
                        std::uint8_t len, std::uint8_t* out,
                        std::size_t out_cap) {
  const std::size_t total = static_cast<std::size_t>(len) + 4;  // hdr(2)+crc(2)
  if (out_cap < total) return 0;
  out[0] = static_cast<std::uint8_t>(type);
  out[1] = len;
  if (len && payload) std::memcpy(out + 2, payload, len);
  const std::uint16_t crc = crc16_ccitt(out, static_cast<std::size_t>(len) + 2);
  out[2 + len] = static_cast<std::uint8_t>(crc & 0xFF);
  out[3 + len] = static_cast<std::uint8_t>((crc >> 8) & 0xFF);
  return total;
}

std::size_t parseRecord(const std::uint8_t* in, std::size_t in_len,
                        RecordType* type, const std::uint8_t** payload,
                        std::uint8_t* payload_len, bool* crc_ok) {
  if (in_len < 4) return 0;  // need at least header + crc
  const std::uint8_t len = in[1];
  const std::size_t total = static_cast<std::size_t>(len) + 4;
  if (in_len < total) return 0;
  const std::uint16_t stored =
      static_cast<std::uint16_t>(in[2 + len]) |
      (static_cast<std::uint16_t>(in[3 + len]) << 8);
  const std::uint16_t calc = crc16_ccitt(in, static_cast<std::size_t>(len) + 2);
  if (type) *type = static_cast<RecordType>(in[0]);
  if (payload_len) *payload_len = len;
  if (payload) *payload = in + 2;
  if (crc_ok) *crc_ok = (stored == calc);
  return total;
}

}  // namespace adis
