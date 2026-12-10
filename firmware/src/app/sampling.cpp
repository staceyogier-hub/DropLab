// ADIS ADR firmware — app/sampling.cpp
#include "app/sampling.h"

#include "config.h"

// The Sync Master does not sample sensors, so this translation unit is empty
// for that role (its ring buffer must not be allocated).
#if ADIS_ROLE != ADIS_ROLE_SYNCMASTER

#include <cstring>

#include "core/logging.h"
#include "core/ring_buffer.h"
#include "core/sample_record.h"
#include "platform.h"

namespace adis {
namespace {

#if ADIS_ROLE == ADIS_ROLE_TENSION
using SampleT = TensionSample;
constexpr RecordType kRecordType = RecordType::Tension;
#else
using SampleT = MotionSample;
constexpr RecordType kRecordType = RecordType::Motion;
#endif

// The pre-trigger ring buffer. Placed in OCRAM (RAM2) via DMAMEM so it does not
// crowd the DTCM (RAM1) that holds the stack. Sized from config (pre-trigger +
// drain slack at the role's sample rate).
ADIS_DMAMEM RingBuffer<SampleT, config::kRingCapacity> g_ring;

// Status record payload (Rule 4): overruns + high-water occupancy.
struct StatusPayload {
  std::uint32_t overruns;
  std::uint32_t high_water;
};

}  // namespace

bool Sampler::begin() {
  g_ring.reset();
  seq_ = 0;
  bool ok = true;
  if (in_.highg) ok = in_.highg->begin() && ok;
  if (in_.imu) ok = in_.imu->begin() && ok;
  if (in_.baro) ok = in_.baro->begin() && ok;
  if (in_.load) ok = in_.load->begin() && ok;
  return ok;
}

bool Sampler::sampleOnce(std::uint64_t tick) {
  SampleT s{};
  s.t_s = in_.time ? in_.time->toUtc(tick)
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
    }
  }
#else
  if (in_.highg && in_.highg->read(s.hg_g)) s.flags |= kHighGValid;
  if (in_.imu && in_.imu->read(s.imu_g, s.gyro_dps)) s.flags |= kImuValid;
  if (in_.baro && in_.baro->readAltitude(s.alt_m)) s.flags |= kBaroValid;
#endif

  return g_ring.push(s);  // false => overrun counted in g_ring (Rule 4)
}

std::size_t Sampler::drainToSink(hal::ILogSink& sink) {
  std::size_t written = 0;
  SampleT s{};
  std::uint8_t frame[sizeof(SampleT) + 4];
  while (g_ring.pop(s)) {
    const std::size_t n =
        frameRecord(kRecordType, reinterpret_cast<const std::uint8_t*>(&s),
                    static_cast<std::uint8_t>(sizeof(SampleT)), frame,
                    sizeof(frame));
    if (n == 0 || !sink.write(frame, n)) break;
    written += n;
  }
  return written;
}

bool Sampler::writeStatus(hal::ILogSink& sink) {
  StatusPayload p{g_ring.overruns(),
                  static_cast<std::uint32_t>(g_ring.high_water())};
  std::uint8_t frame[sizeof(StatusPayload) + 4];
  const std::size_t n =
      frameRecord(RecordType::Status, reinterpret_cast<const std::uint8_t*>(&p),
                  static_cast<std::uint8_t>(sizeof(StatusPayload)), frame,
                  sizeof(frame));
  return n != 0 && sink.write(frame, n);
}

std::uint32_t Sampler::overruns() const { return g_ring.overruns(); }
std::size_t Sampler::ringCapacity() const { return g_ring.capacity(); }
std::size_t Sampler::ringStorageBytes() const { return g_ring.storageBytes(); }
std::size_t Sampler::ringHighWater() const { return g_ring.high_water(); }

}  // namespace adis

#endif  // ADIS_ROLE != ADIS_ROLE_SYNCMASTER
