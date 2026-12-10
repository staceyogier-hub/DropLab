// ADIS ADR firmware — drivers/ads1220_load_adc.cpp
//
// Teensy SPI glue for the ADS1220 load link. The datasheet-derived constants and
// the decode maths live in core/ads1220.h (host-tested); this file only does the
// SPI transfers and GPIO. SPI mode 1 is set per transaction so the shared bus can
// carry other devices in their own modes.
#include "drivers/ads1220_load_adc.h"

#if defined(ARDUINO)

#include <Arduino.h>
#include <SPI.h>

#include "core/ads1220.h"
#include "core/calibration.h"

namespace adis {
namespace drivers {
namespace {
// 4 MHz SCLK (250 ns period) — within the datasheet 150 ns minimum, with margin.
constexpr std::uint32_t kSpiHz = 4000000u;
const SPISettings kSpi(kSpiHz, MSBFIRST, SPI_MODE1);  // mode 1: CPOL=0, CPHA=1
}  // namespace

Ads1220LoadAdc::Ads1220LoadAdc(const std::uint8_t* cs_pins, std::uint8_t n,
                               std::uint8_t drdy0, const CalibrationStore& cal)
    : n_(n == 0 ? 1 : (n > kMax ? kMax : n)), drdy0_(drdy0), cal_(cal) {
  for (std::uint8_t i = 0; i < kMax; ++i) {
    cs_[i] = (cs_pins && i < n_) ? cs_pins[i] : (cs_pins ? cs_pins[0] : 0);
  }
}

bool Ads1220LoadAdc::begin() {
  SPI.begin();
  for (std::uint8_t i = 0; i < n_; ++i) {
    pinMode(cs_[i], OUTPUT);
    digitalWrite(cs_[i], HIGH);  // devices idle deselected
  }
  pinMode(drdy0_, INPUT);
  ready_ = true;
  for (std::uint8_t i = 0; i < n_; ++i) ready_ = configure(cs_[i]) && ready_;
  return ready_;
}

bool Ads1220LoadAdc::configure(std::uint8_t cs) {
  // RESET, then wait >= 50 us + 32 modulator clock periods (conservative 200 us).
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::kCmdReset);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();
  delayMicroseconds(200);

  // Write all four configuration registers from register 0.
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::cmdWreg(0, 4));
  for (std::uint8_t i = 0; i < 4; ++i) SPI.transfer(ads1220::kConfig[i]);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();

  // Read them back and compare (Rule 11: do not trust a write we cannot verify).
  std::uint8_t rb[4] = {0, 0, 0, 0};
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::cmdRreg(0, 4));
  for (std::uint8_t i = 0; i < 4; ++i) rb[i] = SPI.transfer(0x00);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();
  for (std::uint8_t i = 0; i < 4; ++i) {
    if (rb[i] != ads1220::kConfig[i]) return false;
  }

  // START/SYNC: begin continuous conversion.
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::kCmdStartSync);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();
  return true;
}

std::int32_t Ads1220LoadAdc::readRaw(std::uint8_t cs) {
  std::uint8_t b[3];
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::kCmdRdata);     // request the latest conversion
  b[0] = SPI.transfer(0x00);
  b[1] = SPI.transfer(0x00);
  b[2] = SPI.transfer(0x00);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();
  return ads1220::rawFromBytes(b[0], b[1], b[2]);
}

bool Ads1220LoadAdc::read(std::uint8_t channel, float& kN) {
  if (!ready_ || channel >= n_) return false;
  const std::int32_t raw = readRaw(cs_[channel]);
  last_raw_[channel] = raw;
  kN = cal_.toKn(channel, raw);  // Rule 8: scale from the SD calibration file
  return true;
}

std::int32_t Ads1220LoadAdc::lastRaw(std::uint8_t channel) const {
  return channel < n_ ? last_raw_[channel] : 0;
}

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
