// ADIS ADR firmware — tools/make_waveform_capture.cpp
//
// End-to-end "what is sampled is what comes out" generator (host-only).
//
// Unlike tools/make_capture.cpp (which drives the LogWriter directly), this
// feeds KNOWN WAVEFORMS into fake sensors and runs them through the REAL
// acquisition path — the same code the firmware runs:
//
//     fake sensors -> Sampler::onSampleTick (ISR role)       [app/sampling.cpp]
//                  -> SPSC ring buffer                        [core/ring_buffer.h]
//                  -> drainToPretrigger / PreTrigger window   [core/pretrigger.h]
//                  -> NodeController trigger engine           [core/node_state.h]
//                  -> flushPretrigger + drainToWriter         [app/sampling.cpp]
//                  -> LogWriter -> ILogSink (this file)       [core/log_writer.cpp]
//
// so the produced .bin exercises sampling, the ring, the pre-trigger history,
// the trigger engine and the logger exactly as on hardware. The role is chosen
// at compile time with -D ADIS_ROLE, matching the firmware images.
//
// It emits two files:
//   <out>.bin       the binary log (fed to tools/adr2csv.py)
//   <out>.truth     the sensor ground truth: for EVERY sample index the exact
//                   float32 the fake sensor produced, so the checker can confirm
//                   each CSV cell equals what was sampled, in the right column,
//                   sign and units — independent of which samples the pre-trigger
//                   window happened to keep.
//
// Modes (argv[2]): normal | overrun | cardfull   (TENSION also: nocal to omit
// the calibration file so the capture is marked uncalibrated; skew to run each
// channel on a DISTINCT oscillator rate so the per-channel DRDY timestamps and
// adr2csv's one-grid resample are exercised — Rev B: the five ADS1220s are NOT
// clock-locked, each free-runs on its own internal oscillator).
//
// This is a host tool: it is NOT compiled into any firmware image.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "app/sampling.h"
#include "config.h"
#include "core/calibration.h"
#include "core/log_format.h"
#include "core/log_writer.h"
#include "core/node_state.h"
#include "hal/hal.h"

using namespace adis;

namespace {

constexpr bool kIsTension = (ADIS_ROLE == ADIS_ROLE_TENSION);

// Sample rate / period. periodUs is an exact integer at both role rates
// (500 Hz -> 2000 us, 2000 Hz -> 500 us), so t_s = i*periodUs/1e6 is exact and a
// step placed at index 2.0*rate lands exactly on t_s = 2.000000.
constexpr double kRate = static_cast<double>(config::kSampleRateHz);
constexpr std::int64_t kPeriodUs =
    config::kSampleRateHz > 0 ? (1000000 / config::kSampleRateHz) : 1000;

// The waveform step (level change on one channel) is placed at t = 2.000 s.
const long kStepIndex = static_cast<long>(2.0 * kRate);

// Capture length fed to the sampler: 4.0 s of ticks (pre-trigger 2 s + live).
const long kNumSamples = static_cast<long>(4.0 * kRate);

// Known waveform for channel `ch` at sample index `i`. PURE + DETERMINISTIC:
// the fake sensor returns exactly this and the .truth sidecar records exactly
// this, so the two are bit-identical. Every channel carries a DIFFERENT shape so
// a cross-wired column would be caught.
float waveform(int ch, long i) {
  const double t = static_cast<double>(i) * static_cast<double>(kPeriodUs) / 1e6;
  const bool stepped = (i >= kStepIndex);
#if ADIS_ROLE == ADIS_ROLE_TENSION
  switch (ch) {
    case 0: return static_cast<float>(0.75 * t);                 // SLING-L1 ramp 0..3 kN
    case 1: return static_cast<float>(1.5 + 1.0 * std::sin(2.0 * M_PI * 10.0 * t));  // L2 10 Hz
    case 2: return stepped ? 6.0f : 1.0f;                        // SLING-L3 step @2.0s -> kN trigger
    case 3: return 2.0f;                                         // SLING-L4 constant
    case 4: return 3.0f;                                         // SLING-APEX constant
    default: return 0.0f;
  }
#else
  switch (ch) {
    case 0: return static_cast<float>(0.1 * t);                  // ax_g ramp
    case 1: return static_cast<float>(0.5 * std::sin(2.0 * M_PI * 10.0 * t));  // ay_g 10 Hz sine
    case 2: return stepped ? 5.0f : 1.0f;                        // az_g step @2.0s -> g trigger
    case 3: return 9.0f;                                         // imu_ax_g constant (logged, no CSV col)
    case 4: return -9.0f;                                        // imu_ay_g constant
    case 5: return 0.25f;                                        // imu_az_g constant
    case 6: return 100.0f;                                       // gx_dps constant
    case 7: return -100.0f;                                      // gy_dps constant
    case 8: return 33.0f;                                        // gz_dps constant
    case 9: return static_cast<float>(1000.0 - 50.0 * t);        // alt_m descending ramp
    default: return 0.0f;
  }
#endif
}

// The sampling ISR reads sensors for the sample currently being built; the
// harness sets this index just before each onSampleTick so all of a sample's
// sensor reads use the same waveform index.
long g_current_i = 0;

// Per-channel-index fractional rate offset (skew mode, 0 otherwise). Channel c
// is modelled as running at rate/(1 + c*tol): its DRDY edge slips c*tol of a
// period further behind the frame tick every sample, so over the capture its
// measured rate differs from channel 0's. Rev B: independent oscillators.
double g_skew_tol = 0.0;

// --- fake sensors: each returns the waveform for the current sample index. ---
struct FakeHighG : hal::IHighGAccel {
  bool begin() override { return true; }
  bool read(float out_g[3]) override {
    out_g[0] = waveform(0, g_current_i);
    out_g[1] = waveform(1, g_current_i);
    out_g[2] = waveform(2, g_current_i);
    return true;
  }
};
struct FakeImu : hal::IImu {
  bool begin() override { return true; }
  bool read(float accel_g[3], float gyro_dps[3]) override {
    accel_g[0] = waveform(3, g_current_i);
    accel_g[1] = waveform(4, g_current_i);
    accel_g[2] = waveform(5, g_current_i);
    gyro_dps[0] = waveform(6, g_current_i);
    gyro_dps[1] = waveform(7, g_current_i);
    gyro_dps[2] = waveform(8, g_current_i);
    return true;
  }
};
struct FakeBaro : hal::IBaro {
  bool begin() override { return true; }
  bool readAltitude(float& alt_m) override {
    alt_m = waveform(9, g_current_i);
    return true;
  }
};
struct FakeLoad : hal::ILoadAdc {
  bool begin() override { return true; }
  std::uint8_t channels() const override { return config::kLoadChannels; }
  bool read(std::uint8_t channel, float& kN) override {
    kN = waveform(channel, g_current_i);
    return true;
  }
  // Rev B: each channel's DRDY edge offset from the frame tick. 0 in normal mode
  // (edges coincident -> adr2csv's one-grid resample is an identity, bit-exact);
  // in skew mode channel c's edge is i*period*c*tol behind, so each channel ends
  // up on its own measured rate (rate/(1 + c*tol)).
  double edgeOffsetS(std::uint8_t channel) const override {
    if (g_skew_tol == 0.0) return 0.0;
    const double period_s = static_cast<double>(kPeriodUs) / 1e6;
    return static_cast<double>(g_current_i) * period_s *
           static_cast<double>(channel) * g_skew_tol;
  }
};

// File-writing log sink with an optional byte budget, to model a full SD card:
// once `budget_` bytes have been written, write() returns false (as SdFat does
// when the card is full), which the LogWriter latches via writeFailed().
class FileSink : public hal::ILogSink {
 public:
  FileSink(const std::string& path, std::uint64_t budget)
      : budget_(budget) {
    fp_ = std::fopen(path.c_str(), "wb");
  }
  ~FileSink() override { if (fp_) std::fclose(fp_); }
  bool ok() const { return fp_ != nullptr; }
  bool begin() override { return fp_ != nullptr; }
  bool write(const std::uint8_t* data, std::size_t len) override {
    if (!fp_) return false;
    if (budget_ != 0 && written_ + len > budget_) return false;  // card full
    const std::size_t n = std::fwrite(data, 1, len, fp_);
    written_ += n;
    return n == len;
  }
  bool flush() override { return fp_ && std::fflush(fp_) == 0; }
  bool close() override {
    if (!fp_) return false;
    std::fclose(fp_);
    fp_ = nullptr;
    return true;
  }
  std::uint64_t written() const { return written_; }

 private:
  std::FILE* fp_ = nullptr;
  std::uint64_t budget_ = 0;
  std::uint64_t written_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr,
                 "usage: %s <out-prefix> [normal|overrun|cardfull|nocal|skew]\n",
                 argv[0]);
    return 2;
  }
  const std::string prefix = argv[1];
  const std::string mode = (argc >= 3) ? argv[2] : "normal";
  const std::string bin_path = prefix + ".bin";
  const std::string truth_path = prefix + ".truth";

  const bool want_cal = kIsTension && (mode != "nocal");

  // Skew mode (TENSION only): run each channel on its own oscillator rate so the
  // per-channel timestamps diverge and adr2csv must resample onto one grid.
  if (mode == "skew") {
    if (!kIsTension) {
      std::fprintf(stderr, "skew mode is TENSION-only\n");
      return 2;
    }
    g_skew_tol = 0.01;  // 1 %/channel-index: ch0=2000, ch4~1923 Hz (clearly split)
  }

  // Card-full budget: enough for the header + a few hundred records, then full.
  std::uint64_t budget = 0;
  if (mode == "cardfull") {
    budget = logfmt::kHeaderSize +
             300ull * logfmt::sampleRecordSize(Sampler::channelCount());
  }

  FileSink sink(bin_path, budget);
  if (!sink.ok()) {
    std::fprintf(stderr, "cannot open %s\n", bin_path.c_str());
    return 2;
  }
  LogWriter writer(sink);

  // --- calibration store (TENSION, unless nocal) --------------------------
  CalibrationStore cal;
  if (want_cal) {
    cal.setNodeId("TENS-UNIT-1");
    // A distinct, recognisable zero + scale per channel so the checker can
    // confirm the exact numbers travel into the header and out of adr2csv.
    for (std::uint8_t c = 0; c < config::kLoadChannels; ++c) {
      cal.setZeroCount(c, 100 + 10 * c);
      cal.setScale(c, 0.00040000f + 0.00001000f * c);
    }
  }

  // --- real sampler fed by the fake waveform sensors ----------------------
  FakeHighG highg;
  FakeImu imu;
  FakeBaro baro;
  FakeLoad load;
  Sampler::Inputs in;
  in.clock = nullptr;
  in.time = nullptr;  // tick/1e6 timebase: exact t_s from integer periodUs ticks
  if (!kIsTension) {
    in.highg = &highg;
    in.imu = &imu;
    in.baro = &baro;
  } else {
    in.load = &load;
  }
  Sampler sampler(in);
  if (!sampler.begin()) {
    std::fprintf(stderr, "sampler.begin() failed\n");
    return 2;
  }

  // --- controller: arm, then trigger on the step -------------------------
  NodeConfig cfg = NodeConfig::defaultConfig();
  cfg.post_trigger_s = 1.5f;        // bounded capture (pre window holds the ~2 s
                                    // of pre-step data available; + post 1.5 s)
  if (kIsTension) cfg.kn_threshold = 4.0f;  // default 0 disables kN trigger; enable it
  NodeController ctrl(cfg);
  ctrl.setSensorsHealthy(true);
  ctrl.setCardReady(true);
  ctrl.setBatteryLow(false);
  ctrl.setTimeLocked(true);

  // Build a header carrying the calibration provenance, exactly as main.cpp.
  auto build_header = [&]() {
    logfmt::HeaderInfo h;
    h.role = ADIS_ROLE;
    h.row_rate_hz = config::kSampleRateHz;
    h.start_utc_us = 0;
    sampler.describeChannels(h);
    std::snprintf(h.node_id, sizeof h.node_id, "%s",
                  cal.hasNodeId() ? cal.nodeId() : config::kRoleName);
#if ADIS_ROLE == ADIS_ROLE_TENSION
    if (cal.hasNodeId())
      std::snprintf(h.calibration_id, sizeof h.calibration_id, "%s",
                    cal.nodeId());
    for (std::uint16_t c = 0;
         c < config::kLoadChannels && c < logfmt::kMaxChannels; ++c) {
      h.cal_zero[c] = cal.channel(static_cast<std::uint8_t>(c)).zero_count;
      h.cal_scale[c] = cal.channel(static_cast<std::uint8_t>(c)).kN_per_count;
      // Per-channel MEASURED rate seen so far (Rev B). Mirrors main.cpp: the
      // ADS1220s free-run from begin(), so a warm-up before arm populates the
      // meter and the header carries the device's real measured rate.
      h.channel_rate_hz[c] = sampler.channelRateHz(c);
    }
    h.calibration_in_use = cal.calibrated(config::kLoadChannels);
#else
    h.calibration_in_use = false;
#endif
    return h;
  };

  std::uint64_t prealloc = logfmt::kHeaderSize +
      static_cast<std::uint64_t>(4.0 * kRate) *
          logfmt::sampleRecordSize(Sampler::channelCount()) +
      logfmt::kFooterSize;

  // apply one controller outcome against the writer/sink (mirrors main.cpp).
  bool stopped_card_full = false;
  auto apply = [&](const NodeOutcome& o) {
    if (o.open_file) {
      if (!writer.begin(build_header(), prealloc)) {
        std::fprintf(stderr, "writer.begin() failed\n");
      }
    }
    if (o.flush_pretrigger && writer.open()) sampler.flushPretrigger(writer);
    if (o.write_trigger && writer.open()) {
      writer.writeTrigger(
          static_cast<std::int64_t>(std::llround(o.trigger.t_s * 1.0e6)),
          static_cast<std::uint8_t>(o.trigger.source), 0, o.trigger.value);
    }
    if (o.close_file && writer.open()) {
      writer.finish(0, sampler.overruns());
      sink.close();
    }
  };

  // Detect a latched write failure (card full) and stop cleanly, like main.cpp.
  auto stop_on_write_failure = [&]() -> bool {
    if (!writer.open() || !writer.writeFailed()) return false;
    writer.finish(0, sampler.overruns());  // best-effort footer + close
    sink.close();
    stopped_card_full = true;
    apply(ctrl.disarm());
    apply(ctrl.postDrained());
    return true;
  };

  // t_s of a given sample index (same formula as the no-time Sampler path).
  auto t_of = [&](long i) {
    return static_cast<double>(i * kPeriodUs) / 1e6;
  };

  // One main-loop iteration (mirrors the switch in src/main.cpp loop()).
  auto pump = [&]() {
    switch (ctrl.state()) {
      case NodeState::Idle:
      case NodeState::Config:
      case NodeState::Armed: {
        struct Ctx { NodeController* c; NodeOutcome o; bool valid; } ctx{&ctrl, {}, false};
        sampler.drainToPretrigger(
            [](void* v, double t_s, float g, bool have_g, float kN, bool have_kN) {
              auto* cx = static_cast<Ctx*>(v);
              if (cx->valid) return;
              const NodeOutcome o = cx->c->onSample(t_s, g, have_g, kN, have_kN);
              if (o.flush_pretrigger || o.write_trigger) { cx->o = o; cx->valid = true; }
            },
            &ctx);
        if (ctx.valid) apply(ctx.o);
        break;
      }
      case NodeState::Logging:
        sampler.drainToWriter(writer);
        if (stop_on_write_failure()) break;
        apply(ctrl.onTime(t_of(g_current_i)));
        break;
      case NodeState::Post:
        sampler.drainToWriter(writer);
        if (stop_on_write_failure()) break;
        apply(ctrl.postDrained());
        break;
      case NodeState::Offload:
        break;
    }
  };

  apply(ctrl.configComplete(false));  // Config -> Idle

  // Rev B TENSION: the ADS1220s free-run from begin(), so the firmware measures
  // each channel's real rate BEFORE it arms (main.cpp starts the scheduler in
  // setup()). Mirror that here with a short pre-arm warm-up so the header built
  // at arm carries a genuine measured rate, not 0. Motion roles have no such
  // meter, so they arm immediately (unchanged behaviour).
  const long kArmIndex = kIsTension ? static_cast<long>(0.1 * kRate) : 0;
  bool armed_yet = false;
  if (!kIsTension) {
    apply(ctrl.arm());  // Idle -> Armed (opens the file)
    armed_yet = true;
  }

  // Feed the waveform through the real sampling path.
  for (long i = 0; i < kNumSamples; ++i) {
    g_current_i = i;
    sampler.onSampleTick(static_cast<std::uint64_t>(i * kPeriodUs));

    if (!armed_yet && i >= kArmIndex) {
      apply(ctrl.arm());  // header now carries the warmed-up per-channel rate
      armed_yet = true;
    }

    if (mode == "overrun" && i == kStepIndex + 5 && ctrl.state() == NodeState::Logging) {
      // Model the drain task stalled longer than the ring can absorb: push a
      // burst that overflows the ring WITHOUT draining, so the excess is counted
      // as an overrun (Rule 4). These extra ticks are not part of the nominal
      // waveform timeline; they only exercise the overrun counter.
      const std::size_t burst = sampler.ringCapacity() + 50;
      for (std::size_t k = 0; k < burst; ++k) {
        sampler.onSampleTick(static_cast<std::uint64_t>((i + 1 + k) * kPeriodUs));
      }
      // Advance the nominal timeline past the burst so the resumed samples stay
      // monotonic: a real overrun leaves a FORWARD gap (the dropped samples),
      // not a backward time jump.
      i += static_cast<long>(burst);
    }

    pump();
    if (armed_yet && ctrl.state() == NodeState::Idle && !writer.open()) break;
    if (stopped_card_full) break;
  }

  // Drain/close the tail if the capture did not close on its own.
  for (int k = 0; k < 8 && writer.open() && !stopped_card_full; ++k) pump();
  if (writer.open() && !stopped_card_full) {
    // Never reached POST within the fed window: stop cleanly like a disarm.
    apply(ctrl.disarm());
    for (int k = 0; k < 8 && writer.open(); ++k) pump();
    if (writer.open()) { writer.finish(0, sampler.overruns()); sink.close(); }
  }

  // --- sensor ground truth sidecar ---------------------------------------
  std::FILE* tf = std::fopen(truth_path.c_str(), "w");
  if (!tf) {
    std::fprintf(stderr, "cannot open %s\n", truth_path.c_str());
    return 2;
  }
  const std::uint16_t cc = Sampler::channelCount();
  std::fprintf(tf,
               "META role=%d rate=%d channels=%d period_us=%lld n=%ld "
               "step_index=%ld logged=%llu overruns=%lu mode=%s tension=%d "
               "card_full=%d calibrated=%d\n",
               ADIS_ROLE, config::kSampleRateHz, cc,
               static_cast<long long>(kPeriodUs), kNumSamples, kStepIndex,
               static_cast<unsigned long long>(writer.sampleCount()),
               static_cast<unsigned long>(sampler.overruns()), mode.c_str(),
               kIsTension ? 1 : 0, stopped_card_full ? 1 : 0,
               want_cal ? 1 : 0);
  // Channel names (so the checker knows which column each maps to).
  std::fprintf(tf, "NAMES");
  for (std::uint16_t c = 0; c < cc; ++c)
    std::fprintf(tf, " %s", Sampler::channelName(c));
  std::fprintf(tf, "\n");
  // Per-channel calibration (so the checker can verify adr2csv prints them).
  if (want_cal) {
    for (std::uint16_t c = 0; c < config::kLoadChannels; ++c)
      std::fprintf(tf, "CAL %u %d %.9g\n", static_cast<unsigned>(c),
                   cal.channel(static_cast<std::uint8_t>(c)).zero_count,
                   cal.channel(static_cast<std::uint8_t>(c)).kN_per_count);
  }
#if ADIS_ROLE == ADIS_ROLE_TENSION
  // Per-channel oscillator model + the full-capture measured rate. The checker
  // uses these to verify adr2csv reports distinct per-channel rates (skew) or a
  // single shared rate (normal), and that the one-grid resample is identity when
  // the channels are aligned. tol is the modelled rate/(1 + c*tol) spread.
  std::fprintf(tf, "SKEW %.6f\n", g_skew_tol);
  for (std::uint16_t c = 0; c < config::kLoadChannels; ++c)
    std::fprintf(tf, "RATE %u %.6f %.6f\n", static_cast<unsigned>(c),
                 static_cast<double>(config::kSampleRateHz) /
                     (1.0 + static_cast<double>(c) * g_skew_tol),
                 static_cast<double>(sampler.channelRateHz(c)));
#endif
  // Ground truth for every sample index on the nominal timeline.
  for (long i = 0; i < kNumSamples; ++i) {
    std::fprintf(tf, "S %ld %lld", i,
                 static_cast<long long>(i * kPeriodUs));
    for (std::uint16_t c = 0; c < cc; ++c)
      std::fprintf(tf, " %.9g", waveform(c, i));
    std::fprintf(tf, "\n");
  }
  std::fclose(tf);

  std::fprintf(stderr,
               "wrote %s (%llu bytes), logged=%llu samples, overruns=%lu, "
               "mode=%s card_full=%d\n",
               bin_path.c_str(),
               static_cast<unsigned long long>(sink.written()),
               static_cast<unsigned long long>(writer.sampleCount()),
               static_cast<unsigned long>(sampler.overruns()), mode.c_str(),
               stopped_card_full ? 1 : 0);
  return 0;
}
