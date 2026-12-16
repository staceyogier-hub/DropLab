// ADIS ADR firmware — board_pins.h
//
// Authoritative pin map for the ADR carrier (Teensy 4.1). These values come
// from the ADR carrier connection list / hardware spec. When the authoritative
// ADR_carrier_connections.csv is restored to the repo, this file must be
// checked against it line-by-line and any discrepancy resolved in favour of the
// CSV (see open questions in CLAUDE.md).
//
// HARD RULE: the Teensy 4.1 is NOT 5 V tolerant. Every signal here is 3.3 V.
//
// This header has no behaviour — just named constants — so it is safe to
// include from both the Teensy build and documentation. It intentionally does
// not pull in <Arduino.h>.

#pragma once

#include <cstdint>

namespace adis {
namespace pins {

// --- Bus split (open questions #3/#7, resolved — see CLAUDE.md) ---
// SPI  (SCK 13, MOSI 11, MISO 12): SAMPLED SENSORS ONLY (ADXL375, ISM330DHCX,
//      every ADS1220). Touched only from the sampling interrupt once armed.
// SPI1 (SCK1 27, MOSI1 26, MISO1 39): the RFM95W radio ONLY. Touched only from
//      the main loop. Keeping the radio off the sampled-sensor bus is what lets
//      beacon / roll-call traffic run without delaying or dropping a sample.
// Each device still sets the SPI mode per transaction (the ADS1220 needs mode 1).

// Primary SPI bus data pins (Teensy 4.1 core defaults for the SPI object). Named
// here so the CSV cross-check (tools/test_pins.py) can verify them against the
// connection list; the SPI object already uses these pins, so no explicit
// setMOSI/setSCK/setMISO call is needed for the primary bus.
constexpr std::uint8_t kSpiMosi = 11;
constexpr std::uint8_t kSpiMiso = 12;
constexpr std::uint8_t kSpiSck = 13;

// ADXL375 high-g accelerometer (SPI)
constexpr std::uint8_t kHighGCs = 10;
constexpr std::uint8_t kHighGInt = 6;   // ADXL_INT1 data-ready (for the TBD driver)

// ISM330DHCX IMU (SPI)
constexpr std::uint8_t kImuCs = 9;
constexpr std::uint8_t kImuInt = 7;     // IMU_INT1 data-ready (for the TBD driver)

// RFM95W LoRa radio (SPI1) — CONTROL LINK ONLY (arm/trigger/sync/ping/reply).
// MISO1 is pin 39 on the Teensy 4.1 and must be selected with SPI1.setMISO(39).
// Pin choices are from the OQ#7 decision, UNVERIFIED until the carrier CSV is
// restored and the board is in hand.
constexpr std::uint8_t kRadioMosi1 = 26;
constexpr std::uint8_t kRadioSck1 = 27;
constexpr std::uint8_t kRadioMiso1 = 39;
constexpr std::uint8_t kRadioCs = 38;
constexpr std::uint8_t kRadioInt = 37;
constexpr std::uint8_t kRadioRst = 36;

// ADS1220 load-link ADC(s) (SPI mode 1, turbo, 2000 SPS, PGA 128, ratiometric).
// A TENSION node fronts up to 5 load links, chip-selected on the pins below.
constexpr std::uint8_t kLoadAdcCs0 = 14;
constexpr std::uint8_t kLoadAdcDrdy0 = 15;       // channel-0 DRDY: the sample clock
constexpr std::uint8_t kLoadAdcCs[5] = {14, 16, 17, 20, 21};

// Sample-clock wiring (Rev B, reconciled 12 Dec 2026 — see CLAUDE.md / config.h):
//  * DEFAULT (Rev B): every ADS1220 CLK pin is tied to ground (R26 = 0 Ω fitted),
//    so each device runs on its OWN internal oscillator. There is NO shared clock;
//    each channel is read + timestamped on its OWN DRDY edge (kLoadAdcDrdy[]).
//    Pin 33 (ADC_CLK_T) is a SPARE — nothing drives it; it stays input/high-Z.
//  * OPT-IN (-D ADIS_ADS1220_SHARED_CLOCK): a common external clock on all five
//    CLK pins driven from kLoadAdcClkOut (FlexPWM). OFF by default; UNVERIFIED
//    (CLK-pin availability on the Olimex BB-ADS1220 and achieved frequency).
constexpr std::uint8_t kLoadAdcClkOut = 33;              // spare on Rev B; driven only in the opt-in shared-clock build
constexpr std::uint8_t kLoadAdcDrdy[5] = {15, 23, 24, 25, 28};  // per-device DRDY (one per channel)

// --- I2C bus (Wire): SDA 18 / SCL 19 ---
constexpr std::uint8_t kI2cSda = 18;
constexpr std::uint8_t kI2cScl = 19;
// Barometer + RTC + (Rev B) magnetometer share this bus (addresses set in drivers):
//   * Barometer  — Rev A: BMP390;   Rev B: LPS22HH  (I2C 0x5D)  [driver TBD]
//   * RTC        — Rev A: DS3231SN;  Rev B: DS3231MZ (SOIC-8)    [driver TBD]
//   * Magnetometer — Rev B ONLY: LIS3MDL (I2C 0x1C). STRUCT/CANOPY roles; its own
//     record type, never fused into attitude; its absence is not a fault. [TBD]
// The Rev B part identities and I2C addresses are UNVERIFIED (no driver yet; no
// register value is invented — Rule 11).

// --- GNSS on Serial1: RX 0 / TX 1 @ 38400, 1PPS on pin 5 ---
// Rev A: u-blox NEO-M9N. Rev B: u-blox MAX-M10S with V_BCKP left open, so every
// power-up is a COLD start (no battery-backed ephemeris/hot-start). UNVERIFIED.
constexpr std::uint8_t kGnssRx = 0;
constexpr std::uint8_t kGnssTx = 1;
constexpr std::uint8_t kGnssPps = 5;
constexpr std::uint32_t kGnssBaud = 38400;

// --- Misc ---
constexpr std::uint8_t kStatusLed = 2;
constexpr std::uint8_t kBatterySense = 22;  // A8 / pin 22, 2:1 divider, 1S2P 18650
// Wired trigger INPUT from the Sync Master's open-drain TRIG_OUT (net TRIG_IN).
// Active-low; configured INPUT_PULLUP so it idles HIGH when nothing is plugged in.
constexpr std::uint8_t kTrigIn = 3;

// --- Dock / charge sense (Rev B carrier, 12 Dec 2026) ---
// Both are ACTIVE-LOW, open-drain with pull-ups, so they idle HIGH; read with
// INPUT_PULLUP. (Rev B teensy pinmap: CHG_STAT = pin 4, DOCK_DET = pin 8.)
//   * kChargeStatus (pin 4): BQ24074 charge-status. LOW = charging in progress;
//     a ~2 Hz flash (LOW pulsing) signals a charger safety-timer fault.
//   * kDockDetect (pin 8): dock / charge-power detect. LOW = charge power present
//     (node docked), so the node must NOT arm and the transmitter is inhibited —
//     a docked node is on/near charge in the aircraft or handling area. The
//     active-low→docked logic and the transmit-inhibit-while-docked rule live in
//     core/dock_state.h (host-tested). UNVERIFIED on hardware.
constexpr std::uint8_t kChargeStatus = 4;   // BQ24074 CHG_STAT, active-low
constexpr std::uint8_t kDockDetect = 8;     // dock-power detect, active-low (LOW = docked)

// SD card: Teensy 4.1 built-in SDIO socket (SdFat BUILTIN_SDCARD) — no pin here.

// --- Sync Master console board (role SYNCMASTER; a separate unit) ---
// The Sync Master is the airboss console. It shares the GNSS (Serial1 + PPS 5),
// OLED (I2C 18/19), battery sense (22) and SD socket with the carrier, and the
// radio's CONTROL pins (CS 38 / INT 37 / RST 36). It has its own LED + buttons +
// wired trigger output. Two things differ from the ADR carrier, per
// SyncMaster_connections.csv:
//   * the RFM95W DATA bus is the PRIMARY SPI (MOSI 11 / MISO 12 / SCK 13), NOT
//     SPI1 — the console has no sampled-sensor bus to keep clear, so the radio
//     uses the default SPI pins;
//   * the status LED moves OFF pin 13 (the SPI SCK the radio now drives) to
//     pin 4 so it cannot fight the clock.
// Buttons are active-low with internal pull-ups; the wired trigger output is an
// open-drain pulse (idle released/high, asserted low).
namespace master {
constexpr std::uint8_t kStatusLed = 4;       // moved off SPI SCK (pin 13)
constexpr std::uint8_t kTriggerOut = 6;      // open-drain wired trigger pulse
constexpr std::uint8_t kArmButton = 2;       // active-low, INPUT_PULLUP
constexpr std::uint8_t kTriggerButton = 3;   // active-low, INPUT_PULLUP
// RFM95W on the PRIMARY SPI bus (NOT SPI1). CS/INT/RST are the shared pins
// pins::kRadioCs / kRadioInt / kRadioRst (38 / 37 / 36).
constexpr std::uint8_t kRadioMosi = 11;
constexpr std::uint8_t kRadioMiso = 12;
constexpr std::uint8_t kRadioSck = 13;
}  // namespace master

}  // namespace pins
}  // namespace adis
