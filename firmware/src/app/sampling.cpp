// ADIS ADR firmware — app/sampling.cpp
#include "app/sampling.h"

#include "config.h"

// The Sync Master does not sample sensors, so this translation unit is empty for
// that role (no ring / history must be allocated).
#if ADIS_ROLE != ADIS_ROLE_SYNCMASTER

#include <cmath>
#include <cstring>

#include "core/pretrigger.h"
#include "core/ring_buffer.h"
#include "core/sample_record.h"
#include "core/sample_stats.h"
#include "platform.h"

namespace adis {
namespace {

constexpr std::uint16_t kChannelCount = Sampler::channelCount();

#if ADIS_ROLE == ADIS_ROLE_TENSION
using SampleT = TensionSample;
// Rule 5: a TENSION node emits one node_id per channel. These default names are
// overridden per unit by the SD calibration file (Rule 8); they travel in the
// file header so tools/adr2csv.py can label one CSV row per channel.
const char* const kChannelNames[] = {"SLING-L1", "SLING-L2", "SLING-L3",
                                     "SLING-L4", "SLING-APEX"};
#else
using SampleT = MotionSample;
// Raw logged channels; the host converter maps ax/ay/az -> ax_g.. and alt_m, and
// derives roll/pitch/yaw and vz downstream (fusion stays off the node).
const char* const kChannelNames[] = {"ax_g",   "ay_g",   "az_g",
                                     "imu_ax_g", "imu_ay_g", "imu_az_g",
                                     "gx_dps", "gy_dps", "gz_dps", "alt_m"};
#endif

static_assert(kChannelCount <= logfmt::kMaxChannels,
              "channel count exceeds log-format header slots");
static_assert(kChannelCount <= sizeof(kChannelNames) / sizeof(kChannelNames[0]),
              "channel-name table shorter than channel count");

// The ISR->main queue. Placed in OCRAM (RAM2) via DMAMEM so it does not crowd
// the DTCM (RAM1) that holds the stack.
ADIS_DMAMEM RingBuffer<SampleT, config::kRingCapacity> g_ring;

// The rolling PRETRIGGER_S history window (consumer context only). Also in RAM2.
ADIS_DMAMEM PreTrigger<SampleT, config::kPretriggerCapacity> g_pretrigger;

std::int64_t sampleTimeUs(const SampleT& s) {
  return static_cast<std::int64_t>(std::llround(s.t_s * 1.0e6));
}

#if ADIS_ROLE != ADIS_ROLE_TENSION
// Convert a motion sample to the flat channel-float array the log format stores.
std::uint16_t extractChannels(const SampleT& s, float* out) {
  out[0] = s.hg_g[0];
  out[1] = s.hg_g[1];
  out[2] = s.hg_g[2];
  out[3] = s.imu_g[0];
  out[4] = s.imu_g[1];
  out[5] = s.imu_g[2];
  out[6] = s.gyro_dps[0];
  out[7] = s.gyro_dps[1];
  out[8] = s.gyro_dps[2];
  out[9] = s.alt_m;
  return kChannelCount;
}
#endif

bool writeSample(LogWriter& writer, const SampleT& s) {
#if ADIS_ROLE == ADIS_ROLE_TENSION
  // Rev B: one record PER CHANNEL, each with its own DRDY-edge timestamp
  // (t_s + ch_dt_us[c]). The ADS1220s are not clock-locked, so there is no single
  // row timestamp — adr2csv resamples the per-channel series onto one grid.
  const std::int64_t base_us = sampleTimeUs(s);
  bool ok = true;
  for (std::uint8_t c = 0; c < s.channel_count && c < kMaxLoadChannels; ++c) {
    const std::int64_t t_us = base_us + static_cast<std::int64_t>(s.ch_dt_us[c]);
    if (!writer.writeLoadSample(t_us, c, s.seq, s.kN[c])) { ok = false; break; }
  }
  return ok;
#else
  float ch[kChannelCount];
  const std::uint16_t n = extractChannels(s, ch);
  return writer.writeSample(sampleTimeUs(s), ch, n, s.seq, s.flags);
#endif
}

}  // namespace

bool Sampler::begin() {
  g_ring.reset();
  g_pretrigger.clear();
  seq_ = 0;
  bool ok = true;
  if (in_.highg) ok = in_.highg->begin() && ok;
  if (in_.imu) ok = in_.imu->begin() && ok;
  if (in_.baro) ok = in_.baro->begin() && ok;
  if (in_.load) ok = in_.load->begin() && ok;
  return ok;
}

void Sampler::onSampleTick(std::uint64_t tick) {
  SampleT s{};
  s.t_s = in_.time
              ? in_.time->toUtc(tick)
              : static_cast<double>(tick) * (1.0 / config::kNominalTicksPerSecond);
  s.seq = seq_++;

#if ADIS_ROLE == ADIS_ROLE_TENSION
  if (in_.load) {
    const std::uint8_t n = in_.load->channels();
    s.channel_count = n;
    for (std::uint8_t c = 0; c < n && c < kMaxLoadChannels; ++c) {
      float kN = 0.0f;
      if (in_.load->read(c, kN)) {
        s.kN[c] = kN;
        s.flags = static_cast<std::uint8_t>(s.flags | (1u << c));
      }
      // Each channel's DRDY edge offset from this tick (Rev B: independent
      // oscillators). 0 when the edges are treated as coincident.
      const double edge_s = s.t_s + in_.load->edgeOffsetS(c);
      s.ch_dt_us[c] = static_cast<std::int32_t>(
          std::llround((edge_s - s.t_s) * 1.0e6));
      rate_meter_.sample(c, edge_s);  // measure this channel's real rate
    }
  }
#else
  if (in_.highg && in_.highg->read(s.hg_g)) s.flags |= kHighGValid;
  if (in_.imu && in_.imu->read(s.imu_g, s.gyro_dps)) s.flags |= kImuValid;
  if (in_.baro && in_.baro->readAltitude(s.alt_m)) s.flags |= kBaroValid;
#endif

  g_ring.push(s);  // a rejected push is counted as an overrun (Rule 4)
}

std::size_t Sampler::drainToPretrigger(SampleTap tap, void* ctx) {
  std::size_t moved = 0;
  SampleT s{};
  while (g_ring.pop(s)) {
    g_pretrigger.push(s);
    ++moved;
    if (tap) {
#if ADIS_ROLE == ADIS_ROLE_TENSION
      std::uint8_t which = 0;
      const float mx = maxTensionKn(s.kN, s.channel_count, which);
      tap(ctx, s.t_s, 0.0f, false, mx, true);
#else
      float g3[3];
      bool have_g = false;
      if (s.flags & kHighGValid) {
        g3[0] = s.hg_g[0]; g3[1] = s.hg_g[1]; g3[2] = s.hg_g[2];
        have_g = true;
      } else if (s.flags & kImuValid) {
        g3[0] = s.imu_g[0]; g3[1] = s.imu_g[1]; g3[2] = s.imu_g[2];
        have_g = true;
      }
      const float g = have_g ? resultantG(g3) : 0.0f;
      tap(ctx, s.t_s, g, have_g, 0.0f, false);
#endif
    }
  }
  return moved;
}

std::size_t Sampler::flushPretrigger(LogWriter& writer) {
  std::size_t written = 0;
  bool ok = true;
  g_pretrigger.forEach([&](const SampleT& s) {
    if (ok && writeSample(writer, s)) ++written;
    else ok = false;
  });
  g_pretrigger.clear();
  return written;
}

std::size_t Sampler::drainToWriter(LogWriter& writer) {
  std::size_t written = 0;
  SampleT s{};
  while (g_ring.pop(s)) {
    if (!writeSample(writer, s)) break;
    ++written;
  }
  return written;
}

void Sampler::describeChannels(logfmt::HeaderInfo& h) const {
  h.channel_count = kChannelCount;
#if ADIS_ROLE == ADIS_ROLE_TENSION
  // TENSION logs per-channel LoadSample records, not one Sample per row.
  h.sample_rec_size = logfmt::kLoadSampleRecordSize;
#endif
  for (std::uint16_t c = 0; c < kChannelCount; ++c) {
    std::strncpy(h.channel_names[c], kChannelNames[c], logfmt::kNameLen);
    h.channel_names[c][logfmt::kNameLen] = '\0';
  }
}

const char* Sampler::channelName(std::uint16_t index) {
  return index < kChannelCount ? kChannelNames[index] : "";
}

float Sampler::channelRateHz(std::uint16_t channel) const {
#if ADIS_ROLE == ADIS_ROLE_TENSION
  return rate_meter_.rateHz(static_cast<std::uint8_t>(channel));
#else
  (void)channel;
  return 0.0f;
#endif
}

std::uint32_t Sampler::overruns() const { return g_ring.overruns(); }
std::size_t Sampler::ringCapacity() const { return g_ring.capacity(); }
std::size_t Sampler::ringStorageBytes() const { return g_ring.storageBytes(); }
std::size_t Sampler::ringHighWater() const { return g_ring.high_water(); }
std::size_t Sampler::pretriggerCapacity() const { return g_pretrigger.capacity(); }
std::size_t Sampler::pretriggerSize() const { return g_pretrigger.size(); }
std::size_t Sampler::pretriggerStorageBytes() const {
  return sizeof(SampleT) * config::kPretriggerCapacity;
}

}  // namespace adis

#endif  // ADIS_ROLE != ADIS_ROLE_SYNCMASTER
