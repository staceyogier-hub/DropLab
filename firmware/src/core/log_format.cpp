// ADIS ADR firmware — core/log_format.cpp
#include "core/log_format.h"

#include <cstring>

namespace adis {
namespace logfmt {
namespace {

inline void putU16(std::uint8_t* p, std::uint16_t v) {
  p[0] = static_cast<std::uint8_t>(v & 0xFF);
  p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}
inline void putU32(std::uint8_t* p, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
inline void putU64(std::uint8_t* p, std::uint64_t v) {
  for (int i = 0; i < 8; ++i) p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}
inline void putI64(std::uint8_t* p, std::int64_t v) {
  putU64(p, static_cast<std::uint64_t>(v));
}
inline void putF32(std::uint8_t* p, float v) {
  std::uint32_t bits;
  std::memcpy(&bits, &v, 4);
  putU32(p, bits);
}
inline void putI32(std::uint8_t* p, std::int32_t v) {
  putU32(p, static_cast<std::uint32_t>(v));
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
inline std::int32_t getI32(const std::uint8_t* p) {
  return static_cast<std::int32_t>(getU32(p));
}
inline float getF32(const std::uint8_t* p) {
  const std::uint32_t bits = getU32(p);
  float v;
  std::memcpy(&v, &bits, 4);
  return v;
}
inline void putName(std::uint8_t* p, const char* s) {
  std::memset(p, 0, kNameLen);
  if (!s) return;
  std::size_t n = std::strlen(s);
  if (n > kNameLen) n = kNameLen;
  std::memcpy(p, s, n);
}

}  // namespace

std::uint32_t crc32_init() { return 0xFFFFFFFFu; }

std::uint32_t crc32_update(std::uint32_t crc, const std::uint8_t* data,
                           std::size_t len) {
  for (std::size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      const std::uint32_t mask = -(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return crc;
}

std::uint32_t crc32_final(std::uint32_t crc) { return ~crc; }

std::uint32_t crc32(const std::uint8_t* data, std::size_t len) {
  return crc32_final(crc32_update(crc32_init(), data, len));
}

std::size_t serialiseHeader(const HeaderInfo& h, std::uint8_t* out,
                            std::size_t out_cap) {
  if (out_cap < kHeaderSize) return 0;
  std::memset(out, 0, kHeaderSize);
  std::memcpy(out + 0, kFileMagic, 4);
  putU16(out + 4, h.format_version);
  putU16(out + 6, static_cast<std::uint16_t>(kHeaderSize));
  putU32(out + 8, h.firmware_version);
  putU16(out + 12, h.role);
  putU16(out + 14, h.channel_count);
  putU32(out + 16, h.row_rate_hz);
  out[20] = h.time_source;
  out[21] = h.calibration_in_use ? 0x01 : 0x00;
  const std::uint16_t srs =
      h.sample_rec_size != 0
          ? h.sample_rec_size
          : static_cast<std::uint16_t>(sampleRecordSize(h.channel_count));
  putU16(out + 22, srs);
  putU16(out + 24, static_cast<std::uint16_t>(kTriggerRecordSize));
  // 26..32 reserved (zero)
  putI64(out + 32, h.start_utc_us);
  putI64(out + 40, h.est_time_error_us);
  putName(out + 48, h.node_id);
  putName(out + 64, h.calibration_id);
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    putName(out + 80 + c * kNameLen, h.channel_names[c]);
  }
  // Per-channel calibration provenance (Rule 8). channel_names end at
  // 80 + kMaxChannels*kNameLen = 272; cal_zero (12 x int32) spans 272..320 and
  // cal_scale (12 x float32) spans 320..368. 368..(kHeaderSize-4) stay reserved.
  constexpr std::size_t kCalZeroOff = 80 + kMaxChannels * kNameLen;      // 272
  constexpr std::size_t kCalScaleOff = kCalZeroOff + kMaxChannels * 4;   // 320
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    putI32(out + kCalZeroOff + c * 4, h.cal_zero[c]);
    putF32(out + kCalScaleOff + c * 4, h.cal_scale[c]);
  }
  // Per-channel measured rate (12 x float32) spans 368..416 (prev. reserved).
  constexpr std::size_t kChanRateOff = kCalScaleOff + kMaxChannels * 4;  // 368
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    putF32(out + kChanRateOff + c * 4, h.channel_rate_hz[c]);
  }
  // 416 .. (kHeaderSize-4) reserved (zero)
  putU32(out + (kHeaderSize - 4), crc32(out, kHeaderSize - 4));
  return kHeaderSize;
}

std::size_t serialiseSample(std::int64_t t_us, const float* channels,
                            std::uint16_t channel_count, std::uint16_t seq,
                            std::uint8_t flags, std::uint8_t* out,
                            std::size_t out_cap) {
  const std::size_t sz = sampleRecordSize(channel_count);
  if (out_cap < sz) return 0;
  out[0] = static_cast<std::uint8_t>(RecordType::Sample);
  out[1] = flags;
  putU16(out + 2, seq);
  putI64(out + 4, t_us);
  for (std::uint16_t c = 0; c < channel_count; ++c) {
    putF32(out + 12 + c * 4, channels ? channels[c] : 0.0f);
  }
  return sz;
}

std::size_t serialiseLoadSample(std::int64_t t_us, std::uint8_t channel,
                                std::uint16_t seq, float kN, std::uint8_t* out,
                                std::size_t out_cap) {
  if (out_cap < kLoadSampleRecordSize) return 0;
  out[0] = static_cast<std::uint8_t>(RecordType::LoadSample);
  out[1] = channel;
  putU16(out + 2, seq);
  putI64(out + 4, t_us);
  putF32(out + 12, kN);
  return kLoadSampleRecordSize;
}

std::size_t serialiseTrigger(std::int64_t t_us, std::uint8_t source,
                             std::uint16_t seq, float value, std::uint8_t* out,
                             std::size_t out_cap) {
  if (out_cap < kTriggerRecordSize) return 0;
  out[0] = static_cast<std::uint8_t>(RecordType::Trigger);
  out[1] = source;
  putU16(out + 2, seq);
  putI64(out + 4, t_us);
  putF32(out + 12, value);
  return kTriggerRecordSize;
}

std::size_t serialiseTimeState(std::int64_t t_us, std::uint8_t state,
                               std::uint8_t source, std::int64_t est_err_us,
                               std::uint8_t* out, std::size_t out_cap) {
  if (out_cap < kTimeStateRecordSize) return 0;
  std::memset(out, 0, kTimeStateRecordSize);
  out[0] = static_cast<std::uint8_t>(RecordType::TimeState);
  out[1] = state;
  out[2] = source;
  // out[3] reserved
  putI64(out + 4, t_us);
  putI64(out + 12, est_err_us);
  // out[20..24] reserved
  return kTimeStateRecordSize;
}

std::size_t serialiseWriteLatency(std::int64_t t_us, std::uint32_t max_write_us,
                                  std::uint16_t burst_count, std::uint8_t* out,
                                  std::size_t out_cap) {
  if (out_cap < kWriteLatencyRecordSize) return 0;
  std::memset(out, 0, kWriteLatencyRecordSize);
  out[0] = static_cast<std::uint8_t>(RecordType::WriteLatency);
  // out[1] reserved
  putU16(out + 2, burst_count);
  putI64(out + 4, t_us);
  putU32(out + 12, max_write_us);
  return kWriteLatencyRecordSize;
}

std::size_t serialiseFooter(const FooterInfo& f, std::uint8_t* out,
                            std::size_t out_cap) {
  if (out_cap < kFooterSize) return 0;
  std::memset(out, 0, kFooterSize);
  std::memcpy(out + 0, kFooterMagic, 4);
  putU16(out + 4, static_cast<std::uint16_t>(kFooterSize));
  // 6..8 reserved
  putU64(out + 8, f.sample_count);
  putU64(out + 16, f.overrun_count);
  putU64(out + 24, f.trigger_count);
  putI64(out + 32, f.end_utc_us);
  putU32(out + 40, f.record_area_crc32);
  putU32(out + 44, crc32(out, 44));
  return kFooterSize;
}

bool parseHeader(const std::uint8_t* in, std::size_t in_len, HeaderInfo& out,
                 bool& crc_ok) {
  crc_ok = false;
  if (in_len < kHeaderSize) return false;
  if (std::memcmp(in, kFileMagic, 4) != 0) return false;
  out.format_version = getU16(in + 4);
  out.firmware_version = getU32(in + 8);
  out.role = getU16(in + 12);
  out.channel_count = getU16(in + 14);
  out.row_rate_hz = getU32(in + 16);
  out.sample_rec_size = getU16(in + 22);
  out.time_source = in[20];
  out.calibration_in_use = (in[21] & 0x01) != 0;
  out.start_utc_us = static_cast<std::int64_t>(getU64(in + 32));
  out.est_time_error_us = static_cast<std::int64_t>(getU64(in + 40));
  std::memcpy(out.node_id, in + 48, kNameLen);
  out.node_id[kNameLen] = '\0';
  std::memcpy(out.calibration_id, in + 64, kNameLen);
  out.calibration_id[kNameLen] = '\0';
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    std::memcpy(out.channel_names[c], in + 80 + c * kNameLen, kNameLen);
    out.channel_names[c][kNameLen] = '\0';
  }
  constexpr std::size_t kCalZeroOff = 80 + kMaxChannels * kNameLen;      // 272
  constexpr std::size_t kCalScaleOff = kCalZeroOff + kMaxChannels * 4;   // 320
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    out.cal_zero[c] = getI32(in + kCalZeroOff + c * 4);
    out.cal_scale[c] = getF32(in + kCalScaleOff + c * 4);
  }
  constexpr std::size_t kChanRateOff = kCalScaleOff + kMaxChannels * 4;  // 368
  for (std::size_t c = 0; c < kMaxChannels; ++c) {
    out.channel_rate_hz[c] = getF32(in + kChanRateOff + c * 4);
  }
  crc_ok = (getU32(in + (kHeaderSize - 4)) == crc32(in, kHeaderSize - 4));
  return true;
}

}  // namespace logfmt
}  // namespace adis
