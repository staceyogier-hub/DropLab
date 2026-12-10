// ADIS ADR firmware — src/main.cpp (ADR node entry point)
//
// SKELETON wiring. It instantiates the real modules (time sync, triggers,
// sampler with its pre-trigger ring buffer, serial console, SD log sink) so the
// image links and the ring buffer is allocated and measurable, but the sensor
// HAL inputs are null until the concrete drivers are written (Rule 11), and the
// IntervalTimer/DRDY sampling cadence is not yet connected. No behaviour is
// invented here.
//
// The Sync Master build (ADIS_ROLE_SYNCMASTER) provides its own entry point in
// syncmaster.cpp; this file is empty for that role.

#include "config.h"

#if ADIS_ROLE != ADIS_ROLE_SYNCMASTER

#include <Arduino.h>

#include "app/sampling.h"
#include "app/serial_console.h"
#include "board_pins.h"
#include "core/time_sync.h"
#include "core/triggers.h"
#include "drivers/sd_log_sink.h"
#include "platform.h"

namespace {
using namespace adis;

TimeSync g_time(config::kNominalTicksPerSecond);
TriggerEngine g_trigger;
Sampler::Inputs g_inputs;  // all null until concrete drivers land
Sampler g_sampler(g_inputs);
drivers::SdLogSink g_sink("ADRLOG00.BIN");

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
    Serial.print(F(" overruns="));
    Serial.println(static_cast<unsigned long>(g_sampler.overruns()));
  }
  volatile bool manual_mark_pending = false;
};

ConsoleHandler g_handler;
SerialConsole g_console(Serial, g_handler);

}  // namespace

void setup() {
  pinMode(pins::kStatusLed, OUTPUT);
  digitalWrite(pins::kStatusLed, HIGH);

  Serial.begin(115200);
  g_console.begin();

  // Placeholder timebase anchor until the GNSS/RTC drivers discipline it.
  g_time.discipline(0, 0.0, TimeSync::Source::Rtc, 1.0);

  g_sampler.begin();
  g_sink.begin();  // false without a card in the skeleton; ignored here

  g_trigger.setConfig(TriggerConfig{config::kTrigGThresholdDefault,
                                    config::kTrigKnThresholdDefault, true, true});
  g_trigger.arm();

  // Bring-up aid: report the pre-trigger ring footprint over serial.
  Serial.print(F("ring capacity="));
  Serial.print(static_cast<unsigned long>(g_sampler.ringCapacity()));
  Serial.print(F(" bytes="));
  Serial.println(static_cast<unsigned long>(g_sampler.ringStorageBytes()));
}

void loop() {
  g_console.poll();

  // TODO(after drivers): drive g_sampler.sampleOnce(tick) from an IntervalTimer
  // / DRDY ISR at config::kSampleRateHz (Rule 2); drain to g_sink (Rule 3);
  // periodically write a Status record with the overrun count (Rule 4).

  digitalWrite(pins::kStatusLed, ((millis() / 500) & 1u) ? HIGH : LOW);
}

#endif  // ADIS_ROLE != ADIS_ROLE_SYNCMASTER
