// ADIS ADR firmware — src/syncmaster.cpp (Sync Master entry point)
//
// The Sync Master is the airboss's console node (control link only — Rule 1). It
//   * broadcasts a 1 Hz sync beacon carrying UTC, disciplined to its OWN GNSS
//     PPS via the same Timebase the ADR nodes use (Rule 6);
//   * relays arm / trigger / ping commands typed at its USB console, each with a
//     fresh sequence (retransmitted a few times so a lossy link still delivers
//     one copy that the nodes accept exactly once); and
//   * keeps a roll-call of the expected nodes, updated from their ping replies
//     (node id, state, battery, time quality).
//
// The on-wire packet is the reconstructed, UNVERIFIED 14-byte control frame
// (core/control_packet.h, Rule 10). The link logic (core/radio_link.h) is
// host-tested; the RFM95W physical layer (drivers/rfm95_radio) and the GNSS PPS
// plumbing are stubs (Rule 11), so broadcasts are structurally correct but inert
// until those drivers are written. This file is empty for every non-Sync-Master
// role.

#include "config.h"

#if ADIS_ROLE == ADIS_ROLE_SYNCMASTER

#include <Arduino.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "app/teensy_clock.h"
#include "board_pins.h"
#include "core/control_packet.h"
#include "core/radio_link.h"
#include "core/timebase.h"
#include "drivers/rfm95_radio.h"

namespace {
using namespace adis;

const char* const kVersionString = "1.1.0";

TeensyClock g_clock;
Timebase g_time;  // disciplined to the Sync Master's own GNSS PPS (Rule 6)
drivers::Rfm95Radio g_radio;
MasterLink g_master(config::kExpectedNodeCount);

bool g_beacon_on = true;
std::uint32_t g_last_beacon_ms = 0;
std::uint32_t g_last_blink = 0;
bool g_led = false;

// Console line buffer.
char g_line[48];
std::size_t g_len = 0;

std::uint64_t utcSecondNow() {
  return static_cast<std::uint64_t>(std::floor(g_time.toUtc(g_clock.ticks())));
}

// Send `bytes` of a control frame `copies` times (same sequence) so a lossy link
// still delivers at least one the nodes accept (dedup makes the copies idempotent).
void broadcast(const std::uint8_t* frame, std::size_t len, int copies) {
  for (int i = 0; i < copies; ++i) g_radio.send(frame, len);
}

void sendArm() {
  std::uint8_t f[control::kWireSize];
  const std::size_t n = g_master.buildArm(f, sizeof f);
  broadcast(f, n, 6);
}
void sendTrigger() {
  std::uint8_t f[control::kWireSize];
  const std::size_t n = g_master.buildTrigger(utcSecondNow(), f, sizeof f);
  broadcast(f, n, 6);
}
void sendPing() {
  std::uint8_t f[control::kWireSize];
  const std::size_t n = g_master.buildPing(f, sizeof f);
  broadcast(f, n, 2);
}
void sendBeacon() {
  std::uint8_t f[control::kWireSize];
  const std::size_t n = g_master.buildSync(utcSecondNow(), f, sizeof f);
  g_radio.send(f, n);
}

void printRollCall(Stream& out) {
  out.print(F("roll-call ("));
  out.print(static_cast<int>(g_master.seenCount()));
  out.print(F("/"));
  out.print(static_cast<int>(g_master.expected()));
  out.println(F(" seen):"));
  out.println(F("  node  seen  state  batt_v  time_q"));
  for (std::uint8_t i = 0; i < g_master.expected(); ++i) {
    const MasterLink::Slot& s = g_master.slot(i);
    out.print(F("  "));
    out.print(i);
    out.print(F("     "));
    out.print(s.seen ? F("yes ") : F("no  "));
    out.print(F("  "));
    out.print(s.state);
    out.print(F("      "));
    out.print(s.battery_dV / 10.0f, 1);
    out.print(F("     "));
    out.println(s.time_q);
  }
}

void printStatus(Stream& out) {
  out.print(F("SYNCMASTER beacon="));
  out.print(g_beacon_on ? F("on") : F("off"));
  out.print(F(" time_src=")); out.print(static_cast<int>(g_time.source()));
  out.print(F(" est_err_us="));
  out.print(static_cast<long>(std::llround(g_time.estErrorS() * 1.0e6)));
  out.print(F(" seen="));
  out.print(static_cast<int>(g_master.seenCount()));
  out.print(F("/"));
  out.println(static_cast<int>(g_master.expected()));
}

void printHelp(Stream& out) {
  out.println(F("commands: help | status | version | arm | trigger | ping |"));
  out.println(F("          list | beacon on | beacon off"));
}

void dispatch(const char* line, Stream& out) {
  if (line[0] == '\0') return;
  if (std::strcmp(line, "help") == 0) {
    printHelp(out);
  } else if (std::strcmp(line, "status") == 0) {
    printStatus(out);
  } else if (std::strcmp(line, "version") == 0) {
    out.print(F("ADIS Sync Master ")); out.println(kVersionString);
  } else if (std::strcmp(line, "arm") == 0) {
    sendArm();
    out.println(F("arm broadcast"));
  } else if (std::strcmp(line, "trigger") == 0) {
    sendTrigger();
    out.println(F("trigger broadcast"));
  } else if (std::strcmp(line, "ping") == 0) {
    sendPing();
    out.println(F("ping broadcast"));
  } else if (std::strcmp(line, "list") == 0) {
    printRollCall(out);
  } else if (std::strcmp(line, "beacon on") == 0) {
    g_beacon_on = true;
    out.println(F("beacon on"));
  } else if (std::strcmp(line, "beacon off") == 0) {
    g_beacon_on = false;
    out.println(F("beacon off"));
  } else {
    out.println(F("unknown command (try 'help')"));
  }
}

void pollConsole() {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    if (c == '\r') continue;
    if (c == '\n') {
      g_line[g_len] = '\0';
      dispatch(g_line, Serial);
      g_len = 0;
      continue;
    }
    if (g_len < sizeof g_line - 1) g_line[g_len++] = static_cast<char>(c);
  }
}

void serviceRadio() {
  if (!g_radio.poll()) return;
  std::uint8_t buf[control::kWireSize];
  std::size_t len = 0;
  while (g_radio.receive(buf, sizeof buf, len)) {
    g_master.onReply(buf, len);  // ping replies update the roll-call
  }
}

}  // namespace

void setup() {
  pinMode(pins::kStatusLed, OUTPUT);
  digitalWrite(pins::kStatusLed, HIGH);
  Serial.begin(115200);
  Serial.println(F("ADIS Sync Master ready — type 'help'"));

  // TODO(GNSS driver): feed g_time.onPpsEdge(tick, utc_second) from the NEO-M9N
  // 1PPS + UTC so the beacon is disciplined to GNSS. Placeholder RTC anchor
  // until then (Rule 11 — no invented GNSS behaviour).
  g_time.onRtc(g_clock.ticks(), 0.0);
  g_radio.begin();  // stub until the SX127x driver is written

  g_last_beacon_ms = millis();
}

void loop() {
  pollConsole();
  g_time.service(g_clock.ticks());
  serviceRadio();

  const std::uint32_t now = millis();
  if (g_beacon_on && (now - g_last_beacon_ms) >= config::kLoraBeaconPeriodMs) {
    g_last_beacon_ms = now;
    sendBeacon();  // 1 Hz sync beacon (Rule 6)
  }

  // Heartbeat LED (millis-paced, no delay()).
  if (now - g_last_blink >= 500u) {
    g_last_blink = now;
    g_led = !g_led;
    digitalWrite(pins::kStatusLed, g_led ? HIGH : LOW);
  }
}

#endif  // ADIS_ROLE == ADIS_ROLE_SYNCMASTER
