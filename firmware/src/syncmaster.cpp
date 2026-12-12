// ADIS ADR firmware — src/syncmaster.cpp (Sync Master entry point)
//
// The Sync Master is the airboss console (control link only — Rule 1). ALL of its
// behaviour — the IDLE/ARMED state machine, arm/trigger safety (button hold or
// typed confirm, refuse-until-UTC, refuse-if-a-node-is-silent-unless-overridden,
// trigger-only-when-armed, each command sent 3x with one sequence), transmit
// inhibit (console `radio off` or a both-button hold -> RADIO OFF), the roll-call,
// the SD event log and the 4-line fault-inverting display — lives in the
// framework-free, host-tested MasterController (core/master_app.h). This file is
// only the hardware wiring: clock, timebase, radio (primary SPI on this board),
// SD event log, OLED, battery, buttons, status LED and the open-drain wired
// trigger output.
//
// SKELETON boundaries (Rule 11): the RFM95W (drivers/rfm95_radio, primary SPI)
// SSD1306 OLED (drivers/ssd1306_display) are stubs until their register/library
// init is written, and the GNSS PPS plumbing is not yet feeding the timebase, so
// the console/state-machine/log all work but the radio is inert and the panel is
// dark. The device boots SAFE: IDLE with the radio inhibited, so a watchdog reboot
// never resumes transmitting on its own — the operator types `radio on`.
//
// This file is empty for every non-Sync-Master role.

#include "config.h"

#if ADIS_ROLE == ADIS_ROLE_SYNCMASTER

#include <Arduino.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "app/node_watchdog.h"
#include "app/power.h"
#include "app/teensy_clock.h"
#include "board_pins.h"
#include "core/control_packet.h"
#include "core/master_app.h"
#include "core/radio_link.h"
#include "core/time_anchor.h"
#include "core/timebase.h"
#include "drivers/battery_adc.h"
#include "drivers/rfm95_radio.h"
#include "drivers/sd_log_sink.h"
#include "drivers/ssd1306_display.h"

namespace {
using namespace adis;

// --- hardware + core objects ---
TeensyClock g_clock;
Timebase g_time;  // disciplined to the Sync Master's own GNSS PPS (Rule 6)
// RFM95W on the PRIMARY SPI bus on this board (MOSI 11 / MISO 12 / SCK 13). The
// primary-bus default MISO is already pin 12, so no setMISO is needed (-1).
drivers::Rfm95Radio g_radio(SPI, pins::kRadioCs, pins::kRadioRst, pins::kRadioInt);
drivers::SdLogSink g_sink;         // SD event log (EVENTS.TXT)
drivers::Ssd1306Display g_display; // 128x64 OLED (stub until the driver is written)
drivers::BatteryAdc g_battmon(pins::kBatterySense);
PowerMonitor g_power(g_battmon, config::kMasterLowBatteryVolts);
MasterLink g_master(config::kExpectedNodeCount);

// Ports that bind MasterController to the hardware.
class RadioTx : public IFrameTx {
 public:
  void send(const std::uint8_t* buf, std::size_t len) override {
    g_radio.send(buf, len);
  }
} g_tx;

class SdEventSink : public IEventSink {
 public:
  void append(const char* line) override { g_sink.appendLine("EVENTS.TXT", line); }
} g_eventsink;

class SerialOut : public IConsoleOut {
 public:
  void line(const char* text) override { Serial.println(text); }
} g_out;

MasterController g_app(g_master, g_tx, g_eventsink);

// Console line buffer.
char g_line[64];
std::size_t g_len = 0;

std::uint32_t g_last_display_ms = 0;
std::uint32_t g_last_blink_ms = 0;
bool g_led = false;

// Wired trigger output (open-drain pulse on a TRIGGER edge).
bool g_trig_prev = false;
bool g_pulsing = false;
std::uint32_t g_pulse_ms = 0;

void pollConsole() {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    if (c == '\r') continue;
    if (c == '\n') {
      g_line[g_len] = '\0';
      g_app.onConsoleLine(g_line, g_out);
      g_len = 0;
      continue;
    }
    if (g_len < sizeof g_line - 1) g_line[g_len++] = static_cast<char>(c);
  }
}

void serviceRadio() {
  if (!g_radio.poll()) return;
  std::uint8_t buf[control::kReplyWireSize];
  std::size_t len = 0;
  while (g_radio.receive(buf, sizeof buf, len))
    g_app.recvReply(buf, len, millis());  // roll-call + "reply heard" log
}

MasterController::Status readStatus() {
  MasterController::Status s;
  g_power.poll();
  s.utc = g_time.toUtc(g_clock.ticks());
  s.time_valid = g_time.locked();
  s.satellites = -1;  // UNVERIFIED: GNSS driver not written, satellite count unknown
  s.battery_v = g_power.volts();
  s.battery_low = g_power.low();
  s.card_ready = g_sink.mounted();
  s.radio_hw_ready = g_radio.ready();
  s.time_source = static_cast<int>(g_time.source());
  s.est_err_us = static_cast<long>(std::llround(g_time.estErrorS() * 1.0e6));
  return s;
}

void serviceTriggerOut(std::uint32_t now_ms) {
  const bool t = g_app.triggered();
  if (t && !g_trig_prev) {  // trigger just fired -> assert the open-drain pulse
    digitalWrite(pins::master::kTriggerOut, LOW);
    g_pulsing = true;
    g_pulse_ms = now_ms;
  }
  g_trig_prev = t;
  if (g_pulsing && (now_ms - g_pulse_ms) >= config::kTriggerPulseMs) {
    digitalWrite(pins::master::kTriggerOut, HIGH);  // release (open)
    g_pulsing = false;
  }
}

void renderLed(std::uint32_t now_ms) {
  bool on;
  if (g_app.fault())
    on = (now_ms / 100u) & 1u;      // fast stutter on a fault
  else if (g_app.armed())
    on = true;                      // steady on while armed
  else
    on = (now_ms / 500u) & 1u;      // slow idle blink
  if (now_ms - g_last_blink_ms >= 25u) {
    g_last_blink_ms = now_ms;
    g_led = on;
    digitalWrite(pins::master::kStatusLed, g_led ? HIGH : LOW);
  }
}

}  // namespace

void setup() {
  pinMode(pins::master::kStatusLed, OUTPUT);
  digitalWrite(pins::master::kStatusLed, HIGH);
  pinMode(pins::master::kArmButton, INPUT_PULLUP);
  pinMode(pins::master::kTriggerButton, INPUT_PULLUP);
  pinMode(pins::master::kTriggerOut, OUTPUT_OPENDRAIN);
  digitalWrite(pins::master::kTriggerOut, HIGH);  // released (open-drain idle)

  Serial.begin(115200);
  Serial.println(F("ADIS Sync Master ready - type 'help'"));

  // Timebase anchor (RTC fallback) until the GNSS PPS driver feeds
  // g_time.onPpsEdge(tick, utc_second). anchorFromRtc feeds onRtc ONLY on a real
  // RTC reading; the DS3231 driver is not written yet (Rule 11), so NullRtc
  // fails and the timebase keeps its honest "unknown" error bound. No invented
  // GNSS/RTC behaviour.
  NullRtc g_rtc;
  anchorFromRtc(g_rtc, g_time, g_clock.ticks());

  g_sink.begin();     // mount the SD card for the event log (EVENTS.TXT)
  // Single talker at reset: deselect the radio (the only SPI device on this
  // board) before SPI.begin() runs inside g_radio.begin().
  pinMode(pins::kRadioCs, OUTPUT);
  digitalWrite(pins::kRadioCs, HIGH);
  g_radio.begin();    // primary-SPI radio stub (SX127x init outstanding)
  g_display.begin();  // OLED stub (SSD1306 init outstanding)

  // Boot SAFE: IDLE with the radio inhibited. A watchdog reboot therefore never
  // resumes transmitting on its own; the operator enables with `radio on`.
  g_app.bootSafe();

  // Hardware watchdog: reset the board if loop() stalls past the timeout; on
  // reboot bootSafe() runs again (IDLE, radio off).
  watchdogBegin(config::kWatchdogTimeoutMs);

  g_last_display_ms = millis();
}

void loop() {
  const std::uint32_t now = millis();

  pollConsole();
  watchdogFeed();

  g_time.service(g_clock.ticks());
  g_app.tick(readStatus(), now);

  serviceRadio();            // receive node replies (primary SPI, main loop)
  g_app.serviceBeacon(now);  // 1 Hz sync beacon when enabled + UTC valid

  const bool arm_down = (digitalRead(pins::master::kArmButton) == LOW);
  const bool trig_down = (digitalRead(pins::master::kTriggerButton) == LOW);
  g_app.onButtons(arm_down, trig_down, now, g_out);

  serviceTriggerOut(now);

  if (now - g_last_display_ms >= 250u) {
    g_last_display_ms = now;
    DisplayModel m;
    g_app.renderDisplay(m);
    g_display.show(m);
  }

  renderLed(now);
}

#endif  // ADIS_ROLE == ADIS_ROLE_SYNCMASTER
