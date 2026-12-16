// ADIS ADR firmware — core/calibration.cpp
#include "core/calibration.h"

#include <cstdio>
#include <cstring>

namespace adis {

void CalibrationStore::reset() {
  node_id_[0] = '\0';
  for (std::uint8_t c = 0; c < kChannels; ++c) ch_[c] = ChannelCal{};
}

void CalibrationStore::setNodeId(const char* id) {
  if (!id) {
    node_id_[0] = '\0';
    return;
  }
  std::size_t n = std::strlen(id);
  if (n > 16) n = 16;
  std::memcpy(node_id_, id, n);
  node_id_[n] = '\0';
}

void CalibrationStore::setZeroCount(std::uint8_t ch, std::int32_t count) {
  if (ch < kChannels) ch_[ch].zero_count = count;
}

void CalibrationStore::setScale(std::uint8_t ch, float kN_per_count) {
  if (ch < kChannels) ch_[ch].kN_per_count = kN_per_count;
}

const ChannelCal& CalibrationStore::channel(std::uint8_t ch) const {
  static const ChannelCal kNone{};
  return ch < kChannels ? ch_[ch] : kNone;
}

float CalibrationStore::toKn(std::uint8_t ch, std::int32_t raw_count) const {
  if (ch >= kChannels) return 0.0f;
  const double delta =
      static_cast<double>(raw_count) - static_cast<double>(ch_[ch].zero_count);
  return static_cast<float>(delta * static_cast<double>(ch_[ch].kN_per_count));
}

bool CalibrationStore::calibrated(std::uint8_t active) const {
  if (active > kChannels) active = kChannels;
  for (std::uint8_t c = 0; c < active; ++c) {
    if (ch_[c].kN_per_count == 0.0f) return false;
  }
  return active > 0;
}

bool CalibrationStore::applyLine(const char* line) {
  if (!line) return true;
  char kw[16];
  if (std::sscanf(line, "%15s", kw) != 1) return true;  // blank / whitespace only
  if (kw[0] == '#') return true;                         // comment

  if (std::strcmp(kw, "node_id") == 0) {
    char id[17];
    if (std::sscanf(line, "%*s %16s", id) == 1) {
      setNodeId(id);
      return true;
    }
    return false;
  }
  if (std::strcmp(kw, "zero") == 0) {
    int ch = -1;
    long count = 0;
    if (std::sscanf(line, "%*s %d %ld", &ch, &count) == 2 && ch >= 0 &&
        ch < static_cast<int>(kChannels)) {
      setZeroCount(static_cast<std::uint8_t>(ch),
                   static_cast<std::int32_t>(count));
      return true;
    }
    return false;
  }
  if (std::strcmp(kw, "scale") == 0) {
    int ch = -1;
    double v = 0.0;
    if (std::sscanf(line, "%*s %d %lf", &ch, &v) == 2 && ch >= 0 &&
        ch < static_cast<int>(kChannels)) {
      setScale(static_cast<std::uint8_t>(ch), static_cast<float>(v));
      return true;
    }
    return false;
  }
  return false;  // unrecognised keyword
}

std::size_t CalibrationStore::serialise(char* out, std::size_t cap) const {
  if (!out || cap == 0) return 0;
  std::size_t off = 0;
  auto append = [&](const char* fmt, auto... args) -> bool {
    if (off >= cap) return false;
    const int n = std::snprintf(out + off, cap - off, fmt, args...);
    if (n < 0 || static_cast<std::size_t>(n) >= cap - off) return false;
    off += static_cast<std::size_t>(n);
    return true;
  };
  if (!append("%s", "# ADIS calibration\n")) return 0;  // literal via %s (-Wformat-security)
  if (!append("node_id %s\n", node_id_[0] ? node_id_ : "UNSET")) return 0;
  for (std::uint8_t c = 0; c < kChannels; ++c) {
    if (!append("zero %u %ld\n", static_cast<unsigned>(c),
                static_cast<long>(ch_[c].zero_count)))
      return 0;
    if (!append("scale %u %.8g\n", static_cast<unsigned>(c),
                static_cast<double>(ch_[c].kN_per_count)))
      return 0;
  }
  return off;
}

}  // namespace adis
