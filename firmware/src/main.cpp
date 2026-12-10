// ADIS ADR firmware — src/main.cpp (ADR node entry point)
//
// Wires the core together end to end: a hardware-timed IntervalTimer scheduler
// (Rule 2) fires the Sampler from an ISR; the Sampler pushes into the SPSC ring
// (Rule 3); the main loop drains the ring into the rolling pre-trigger history
// and, on a trigger, flushes that history and streams live samples to the SD log
// through the LogWriter (Rules 4/5/7), flushing ≈1 Hz so a power loss costs at
// most ~1 s (Rule 7).
//
// SKELETON boundaries (no invented behaviour, Rule 11): the sensor HAL inputs are
// null until the concrete drivers are written, so the Sampler logs empty samples;
// the timebase is anchored with a placeholder until the GNSS/RTC drivers
// discipline it; and only the manual-mark trigger path is wired (the g/kN
// detectors need per-sample values the Sampler does not yet expose). The Sync
// Master build (ADIS_ROLE_SYNCMASTER) has its own entry point in syncmaster.cpp.

#include "config.h"

#if ADIS_ROLE != ADIS_ROLE_SYNCMASTER

#include <Arduino.h>

#include <cmath>
#include <cstring>

#include "app/interval_scheduler.h"
#include "app/sampling.h"
#include "app/serial_console.h"
#include "app/teensy_clock.h"
#include "board_pins.h"
#include "core/log_format.h"
#include "core/log_writer.h"
#include "core/timebase.h"
#include "core/triggers.h"
#include "drivers/sd_log_sink.h"
#include "platform.h"

namespace {
using namespace adis;

// Firmware version (major<<16)|(minor<<8)|patch, stamped into the log header.
constexpr std::uint32_t kFirmwareVersion = (1u << 16) | (0u << 8) | 0u;

// How much post-trigger data to pre-allocate for, beyond the pre-trigger window.
constexpr float kPostTriggerSeconds = 10.0f;

TeensyClock g_clock;
Timebase g_time;  // disciplined UTC timebase (Rule 6); defaults from config.h
Sampler::Inputs g_inputs{&g_clock, &g_time, nullptr,
                         nullptr,  nullptr, nullptr};  // sensors: drivers TBD
Sampler g_sampler(g_inputs);
drivers::SdLogSink g_sink("ADRLOG00.BIN");
LogWriter g_writer(g_sink);
IntervalTimerScheduler g_scheduler(g_clock);
TriggerEngine g_trigger;

bool g_capturing = false;      // false = pre-trigger rolling; true = streaming
std::uint32_t g_last_flush_ms = 0;

std::int64_t nowUtcUs() {
  return static_cast<std::int64_t>(std::llround(g_time.toUtc(g_clock.ticks()) * 1.0e6));
}

class ConsoleHandler : public IConsoleHandler {
 public:
  void onArm() override { g_trigger.arm(); }
  void onDisarm() override { g_trigger.disarm(); }
  void onManualMark() override { manual_mark_pending = true; }
  void onStatus() override {
    Serial.print(F("role="));
    Serial.print(config::kRoleName);
    Serial.print(F(" armed="));
    Serial.print(g_trigger.armed() ? 1 : 0);
    Serial.print(F(" capturing="));
    Serial.print(g_capturing ? 1 : 0);
    Serial.print(F(" samples="));
    Serial.print(static_cast<unsigned long>(g_writer.sampleCount()));
    Serial.print(F(" overruns="));
    Serial.println(static_cast<unsigned long>(g_sampler.overruns()));
  }
  volatile bool manual_mark_pending = false;
};

ConsoleHandler g_handler;
SerialConsole g_console(Serial, g_handler);

logfmt::HeaderInfo buildHeader() {
  logfmt::HeaderInfo h;
  h.firmware_version = kFirmwareVersion;
  h.role = ADIS_ROLE;
  h.row_rate_hz = config::kSampleRateHz;
  h.time_source = static_cast<std::uint8_t>(g_time.state());
  h.calibration_in_use = false;  // set once the SD calibration file is loaded
  h.start_utc_us = nowUtcUs();
  h.est_time_error_us =
      static_cast<std::int64_t>(std::llround(g_time.estErrorS() * 1.0e6));
  // node_id comes from the SD calibration file (Rule 8); placeholder until then.
  std::strncpy(h.node_id, config::kRoleName, logfmt::kNameLen);
  g_sampler.describeChannels(h);
  return h;
}

std::uint64_t preallocBytes() {
  const float secs = config::kPretriggerSeconds + kPostTriggerSeconds;
  const std::uint64_t rows =
      static_cast<std::uint64_t>(static_cast<float>(config::kSampleRateHz) * secs);
  return logfmt::kHeaderSize +
         rows * logfmt::sampleRecordSize(Sampler::channelCount()) +
         logfmt::kFooterSize;
}

}  // namespace

void setup() {
  pinMode(pins::kStatusLed, OUTPUT);
  digitalWrite(pins::kStatusLed, HIGH);

  Serial.begin(115200);
  g_console.begin();

  // Placeholder timebase anchor (RTC fallback) until the GNSS PPS / Sync Master
  // beacon drivers feed g_time.onPpsEdge() / onBeacon() to discipline it.
  g_time.onRtc(g_clock.ticks(), 0.0);

  g_sampler.begin();

  // Open + pre-allocate the log and write the header on arm (Rule 7). begin()
  // returns false without a card; the scheduler still runs so overruns/timing
  // are observable on the bench.
  if (g_sink.begin()) {
    g_writer.begin(buildHeader(), preallocBytes());
  }

  g_trigger.setConfig(TriggerConfig{config::kTrigGThresholdDefault,
                                    config::kTrigKnThresholdDefault, true, true});
  g_trigger.arm();

  g_scheduler.start(config::kSampleRateHz, &g_sampler);  // hardware-timed (Rule 2)
  g_last_flush_ms = millis();
}

// Drain timebase state changes to the log and serial (Rule 6).
void logTimeStateChanges() {
  Timebase::StateChange ev[8];
  const std::size_t n = g_time.drainStateChanges(ev, 8);
  for (std::size_t i = 0; i < n; ++i) {
    const std::int64_t t_us =
        static_cast<std::int64_t>(std::llround(ev[i].utc_s * 1.0e6));
    const std::int64_t e_us =
        static_cast<std::int64_t>(std::llround(ev[i].est_err_s * 1.0e6));
    if (g_writer.open()) {
      g_writer.writeTimeState(t_us, static_cast<std::uint8_t>(ev[i].to),
                              static_cast<std::uint8_t>(g_time.source()), e_us);
    }
    Serial.print(F("timebase state="));
    Serial.print(static_cast<int>(ev[i].to));
    Serial.print(F(" est_err_us="));
    Serial.println(static_cast<long>(e_us));
  }
}

void loop() {
  g_console.poll();

  // Advance the disciplined timebase and persist any state change (Rule 6).
  g_time.service(g_clock.ticks());
  logTimeStateChanges();

  if (!g_capturing) {
    // Pre-trigger phase: roll samples through the history window (Rule 7).
    g_sampler.drainToPretrigger();

    TriggerEvent ev;
    bool fired = false;
    if (g_handler.manual_mark_pending) {
      g_handler.manual_mark_pending = false;
      fired = g_trigger.onManual(g_time.toUtc(g_clock.ticks()), ev);
    }
    // TODO(after drivers expose per-sample values): feed onResultantG / onTensionKn.

    if (fired && g_writer.open()) {
      g_writer.writeTrigger(
          static_cast<std::int64_t>(std::llround(ev.t_s * 1.0e6)),
          static_cast<std::uint8_t>(ev.source), 0, ev.value);
      g_sampler.flushPretrigger(g_writer);  // history, oldest first
      g_capturing = true;
    }
  } else {
    // Post-trigger phase: stream live samples straight to the log (Rule 3).
    g_sampler.drainToWriter(g_writer);
  }

  // Flush ≈1 Hz so a power loss costs at most ~1 s of data (Rule 7).
  const std::uint32_t now_ms = millis();
  if (g_writer.open() && (now_ms - g_last_flush_ms) >= 1000u) {
    g_last_flush_ms = now_ms;
    g_writer.flush();
  }

  digitalWrite(pins::kStatusLed,
               g_capturing ? HIGH : (((millis() / 500) & 1u) ? HIGH : LOW));
}

#endif  // ADIS_ROLE != ADIS_ROLE_SYNCMASTER
