// ADIS ADR firmware — src/syncmaster.cpp (Sync Master entry point)
//
// SKELETON. The Sync Master broadcasts the shared sync/arm/trigger control
// packets over the 915 MHz LoRa link (control only — Rule 1). The on-wire
// packet layout is fixed in the original SyncMaster.ino (Rule 10), which is not
// present in this repo, so the radio driver and the real broadcast loop are not
// implemented here; this entry point only brings the board up. No packet layout
// or behaviour is invented (Rule 11).
//
// This file is empty for every non-Sync-Master role.

#include "config.h"

#if ADIS_ROLE == ADIS_ROLE_SYNCMASTER

#include <Arduino.h>

#include "board_pins.h"

namespace {
using namespace adis;
unsigned long g_last_blink = 0;
bool g_led = false;
}  // namespace

void setup() {
  pinMode(pins::kStatusLed, OUTPUT);
  digitalWrite(pins::kStatusLed, HIGH);
  Serial.begin(115200);
  Serial.println(F("ADIS Sync Master (skeleton)"));
  // TODO(after radio driver + restored SyncMaster.ino): init RFM95W, then
  // broadcast sync beacons / relay arm + trigger (Rule 10 fixed layout).
}

void loop() {
  // No delay() in the loop (Rule 2 spirit): millis()-paced heartbeat only.
  const unsigned long now = millis();
  if (now - g_last_blink >= 500) {
    g_last_blink = now;
    g_led = !g_led;
    digitalWrite(pins::kStatusLed, g_led ? HIGH : LOW);
  }
}

#endif  // ADIS_ROLE == ADIS_ROLE_SYNCMASTER
