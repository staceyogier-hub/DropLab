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

// Sample-clock wiring (open question #3, resolved — see CLAUDE.md):
//  * PREFERRED: one common external clock on all five ADS1220 CLK pins, driven
//    from kLoadAdcClkOut (FlexPWM, target ~4.096 MHz). Channel-0 DRDY (pin 15) is
//    the shared sample clock; all five are read in that one interrupt.
//  * FALLBACK (-D ADIS_ADS1220_INTERNAL_CLOCK): internal oscillators, one DRDY
//    line per device (kLoadAdcDrdy[]), each read/timestamped on its own edge.
// All of these pin choices and the CLK-pin availability are UNVERIFIED.
constexpr std::uint8_t kLoadAdcClkOut = 33;              // FlexPWM external clock out
constexpr std::uint8_t kLoadAdcDrdy[5] = {15, 23, 24, 25, 28};  // fallback per-device DRDY

// --- I2C bus (Wire): SDA 18 / SCL 19 ---
constexpr std::uint8_t kI2cSda = 18;
constexpr std::uint8_t kI2cScl = 19;
// BMP390 barometer and DS3231 RTC share this bus (addresses set in drivers).

// --- GNSS (NEO-M9N) on Serial1: RX 0 / TX 1 @ 38400, 1PPS on pin 5 ---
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
