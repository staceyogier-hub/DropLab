// ADIS ADR firmware — tools/make_capture.cpp
//
// Host generator for a synthetic capture, used by the acceptance demo and by
// tools/test_roundtrip.py. It writes a real binary log using the SAME firmware
// code paths as the node (core/log_writer.cpp + core/log_format.cpp) so the
// round-trip test exercises the actual on-SD format — nothing is re-implemented
// here.
//
// Default: a 5-second, 2000 Hz, 5-channel TENSION capture (Rule 5: one node_id
// per channel) with a manual trigger at t = 2.0 s. All channel values are chosen
// to be exactly representable in binary32 so the demo CSV is clean AND the
// round-trip is bit-exact.
//
// Rev B: a TENSION node logs one LoadSample record PER CHANNEL per frame, each
// with its own DRDY-edge timestamp (the five ADS1220s run on independent
// oscillators, no shared clock). This generator writes the channels ALIGNED (one
// shared frame timestamp), which is the degenerate case of independent clocks:
// adr2csv's one-grid resample is then an identity, so the capture stays bit-exact
// through the round-trip.
//
// It also writes a sidecar file of the exact expected values (t_us + raw float32
// per channel) so the Python test can compare bit-exact without trusting this
// program's own text formatting.
//
// Build (see tools/test_roundtrip.py / the Makefile):
//   g++ -std=gnu++17 -Iinclude src/core/log_format.cpp src/core/log_writer.cpp \
//       tools/make_capture.cpp -o make_capture

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core/log_format.h"
#include "core/log_writer.h"
#include "hal/io.h"

namespace {

// A hal::ILogSink that writes straight to a file (the node's SdLogSink role).
class FileLogSink : public adis::hal::ILogSink {
 public:
  explicit FileLogSink(const char* path) : f_(std::fopen(path, "wb")) {}
  ~FileLogSink() override { if (f_) std::fclose(f_); }
  bool ok() const { return f_ != nullptr; }

  bool begin() override { return f_ != nullptr; }
  bool write(const std::uint8_t* d, std::size_t n) override {
    return f_ && std::fwrite(d, 1, n, f_) == n;
  }
  bool flush() override { return f_ && std::fflush(f_) == 0; }
  bool close() override {
    if (f_) { std::fclose(f_); f_ = nullptr; }
    return true;
  }

 private:
  std::FILE* f_;
};

constexpr std::uint16_t kChannels = 5;
constexpr std::uint32_t kRateHz = 2000;
constexpr int kSeconds = 5;
constexpr int kSamples = kRateHz * kSeconds;      // 10000
constexpr std::int64_t kStartUs = 1700000000000000LL;  // arbitrary UTC epoch (us)
constexpr int kTriggerSample = 4000;              // t = 2.000000 s
constexpr int kShockHalfWidth = 80;               // +/-40 ms triangular pulse

const char* const kNames[kChannels] = {"SLING-L1", "SLING-L2", "SLING-L3",
                                        "SLING-L4", "SLING-APEX"};

// Per-channel tension (kN) at sample i. Dyadic increments => exact in float32.
float channelValue(int c, int i) {
  const float baseline = 0.5f * static_cast<float>(c + 1);   // 0.5 .. 2.5 kN
  const int dist = i - kTriggerSample;
  const int ramp = kShockHalfWidth - (dist < 0 ? -dist : dist);
  const float inc = 0.125f * static_cast<float>(c + 1);      // 0.125 .. 0.625
  return ramp > 0 ? baseline + inc * static_cast<float>(ramp) : baseline;
}

// Little-endian writers for the sidecar.
void putU32(std::FILE* f, std::uint32_t v) {
  std::uint8_t b[4];
  for (int i = 0; i < 4; ++i) b[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
  std::fwrite(b, 1, 4, f);
}
void putI64(std::FILE* f, std::int64_t v) {
  std::uint64_t u = static_cast<std::uint64_t>(v);
  std::uint8_t b[8];
  for (int i = 0; i < 8; ++i) b[i] = static_cast<std::uint8_t>((u >> (8 * i)) & 0xFF);
  std::fwrite(b, 1, 8, f);
}
void putF32(std::FILE* f, float v) {
  std::uint32_t bits;
  std::memcpy(&bits, &v, 4);
  putU32(f, bits);
}

}  // namespace

int main(int argc, char** argv) {
  const char* bin_path = argc > 1 ? argv[1] : "capture.bin";
  const char* exp_path = argc > 2 ? argv[2] : "capture.expected";

  FileLogSink sink(bin_path);
  if (!sink.ok()) {
    std::fprintf(stderr, "cannot open %s for writing\n", bin_path);
    return 2;
  }
  sink.begin();

  adis::LogWriter writer(sink);

  adis::logfmt::HeaderInfo h;
  h.firmware_version = (1u << 16);           // 1.0.0
  h.role = 4;                                // ADIS_ROLE_TENSION
  h.channel_count = kChannels;
  h.row_rate_hz = kRateHz;
  h.time_source = 2;                         // Timebase::State::Gnss at start
  h.calibration_in_use = true;
  h.start_utc_us = kStartUs;
  h.est_time_error_us = 25;                  // 25 us, as a GNSS-PPS node might log
  // Rev B: per-channel LoadSample records (16 bytes), and the per-channel measured
  // rate in the header. These channels are logged aligned at the nominal rate.
  h.sample_rec_size = adis::logfmt::kLoadSampleRecordSize;
  std::strncpy(h.node_id, "TENSION-01", adis::logfmt::kNameLen);
  std::strncpy(h.calibration_id, "CAL-DEMO", adis::logfmt::kNameLen);
  for (int c = 0; c < kChannels; ++c) {
    std::strncpy(h.channel_names[c], kNames[c], adis::logfmt::kNameLen);
    h.channel_rate_hz[c] = static_cast<float>(kRateHz);
  }

  if (!writer.begin(h)) {
    std::fprintf(stderr, "writer.begin failed\n");
    return 2;
  }

  // A time-state record at the start: GNSS-locked (state 2), PPS source (3),
  // estimated error 25 us (Rule 6).
  writer.writeTimeState(kStartUs, /*state=Gnss*/ 2, /*source=Pps*/ 3,
                        /*est_err_us=*/ 25);

  // Expected-values sidecar: channel_count, sample_count, then per-sample
  // (t_us, float32 x channel_count).
  std::FILE* exp = std::fopen(exp_path, "wb");
  if (!exp) {
    std::fprintf(stderr, "cannot open %s for writing\n", exp_path);
    return 2;
  }
  putU32(exp, kChannels);
  putU32(exp, static_cast<std::uint32_t>(kSamples));

  float ch[kChannels];
  for (int i = 0; i < kSamples; ++i) {
    const std::int64_t t_us = kStartUs + static_cast<std::int64_t>(i) * 500;  // 2000 Hz
    for (int c = 0; c < kChannels; ++c) ch[c] = channelValue(c, i);

    // Inline the manual trigger just before its sample (as the node would).
    if (i == kTriggerSample) {
      writer.writeTrigger(t_us, 4 /*Manual*/, static_cast<std::uint16_t>(i & 0xFFFF),
                          0.0f);
    }

    // Rev B: one LoadSample record per channel, each carrying its own DRDY-edge
    // timestamp. Here the channels are aligned, so every channel of a frame shares
    // t_us (the degenerate independent-clock case -> adr2csv resample is identity).
    for (int c = 0; c < kChannels; ++c)
      writer.writeLoadSample(t_us, static_cast<std::uint8_t>(c),
                             static_cast<std::uint16_t>(i & 0xFFFF), ch[c]);

    putI64(exp, t_us);
    for (int c = 0; c < kChannels; ++c) putF32(exp, ch[c]);
  }
  std::fclose(exp);

  const std::int64_t end_us = kStartUs + static_cast<std::int64_t>(kSamples - 1) * 500;
  if (!writer.finish(end_us, /*overrun_count=*/0)) {
    std::fprintf(stderr, "writer.finish failed\n");
    return 2;
  }

  std::fprintf(stderr, "wrote %s (%d samples, %d channels, %d Hz) and %s\n",
               bin_path, kSamples, kChannels, kRateHz, exp_path);
  return 0;
}
