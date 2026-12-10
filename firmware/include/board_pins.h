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

// --- Shared SPI bus (Teensy 4.1 primary SPI: SCK 13, MOSI 11, MISO 12) ---
// All SPI devices share these; each has its own chip-select below. The ADS1220
// needs SPI mode 1; others differ, so drivers must set the mode per transaction.

// ADXL375 high-g accelerometer (SPI)
constexpr std::uint8_t kHighGCs = 10;

// ISM330DHCX IMU (SPI)
constexpr std::uint8_t kImuCs = 9;

// RFM95W LoRa radio (SPI) — CONTROL LINK ONLY (arm/trigger/sync/ping)
constexpr std::uint8_t kRadioCs = 38;
constexpr std::uint8_t kRadioInt = 37;
constexpr std::uint8_t kRadioRst = 36;

// ADS1220 load-link ADC(s) (SPI mode 1, turbo, 2000 SPS, PGA 128, ratiometric)
// Primary device: CS 14, DRDY 15. A TENSION node fronts up to 5 load links,
// chip-selected on the pins below.
constexpr std::uint8_t kLoadAdcCs0 = 14;
constexpr std::uint8_t kLoadAdcDrdy0 = 15;
constexpr std::uint8_t kLoadAdcCs[5] = {14, 16, 17, 20, 21};
// DRDY pins for CS 16/17/20/21 are NOT specified in the spec provided —
// OPEN QUESTION (see CLAUDE.md). Only DRDY 15 (for CS 14) is confirmed.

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

// SD card: Teensy 4.1 built-in SDIO socket (SdFat BUILTIN_SDCARD) — no pin here.

}  // namespace pins
}  // namespace adis
