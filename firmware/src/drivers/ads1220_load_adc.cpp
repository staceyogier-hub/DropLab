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

#include "board_pins.h"
#include "config.h"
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
  // Rev B DEFAULT: CLK is tied to ground (internal oscillator), so pin 33 is NOT
  // driven and stays input/high-Z. Only the opt-in shared-clock build
  // (ext_clock_ == true) starts the FlexPWM on pin 33, and it must be running
  // before the devices are reset/configured.
  if (ext_clock_) startExternalClock();
  for (std::uint8_t i = 0; i < n_; ++i) {
    pinMode(cs_[i], OUTPUT);
    digitalWrite(cs_[i], HIGH);  // devices idle deselected
  }
  pinMode(drdy0_, INPUT);  // channel-0 DRDY
  // One DRDY line per device (Rev B: each channel's own sample clock). UNVERIFIED.
  for (std::uint8_t i = 0; i < n_; ++i) pinMode(pins::kLoadAdcDrdy[i], INPUT);
  ready_ = true;
  for (std::uint8_t i = 0; i < n_; ++i) ready_ = configure(cs_[i]) && ready_;
  return ready_;
}

// Documented Arduino PWM API (no invented registers, Rule 11): FlexPWM emits a
// ~50% square wave on the CLK pin. The ADS1220 uses an external clock when one is
// present on CLK at start-up. The ACHIEVED frequency is quantised by the timer and
// MUST be measured on hardware (UNVERIFIED); the resulting sample rate scales with
// it. Whether the ADS1220 needs a register setting to ACCEPT an external clock is
// an open datasheet question — none is written (see configure()).
void Ads1220LoadAdc::startExternalClock() {
  pinMode(pins::kLoadAdcClkOut, OUTPUT);
  analogWriteFrequency(pins::kLoadAdcClkOut,
                       static_cast<float>(config::kAds1220ExtClockTargetHz));
  analogWriteResolution(8);
  analogWrite(pins::kLoadAdcClkOut, 128);  // ~50% duty
}

bool Ads1220LoadAdc::configure(std::uint8_t cs) {
  // Clock source (open question #3): in external-clock mode the common clock is
  // already running on CLK (startExternalClock(), called from begin() before this).
  // Whether the ADS1220 needs a REGISTER SETTING to accept that external clock is
  // an open datasheet question — NO such register is written here (not guessed,
  // Rule 11). If one is required, it is added at this point once confirmed.

  // RESET, then wait the datasheet settle time before the first WREG.
  SPI.beginTransaction(kSpi);
  digitalWrite(cs, LOW);
  SPI.transfer(ads1220::kCmdReset);
  digitalWrite(cs, HIGH);
  SPI.endTransaction();
  delayMicroseconds(config::kAds1220ResetDelayUs);  // 500 us (datasheet-directed)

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

std::size_t Ads1220LoadAdc::readAllRaw(std::int32_t* out, std::size_t cap) {
  std::size_t k = 0;
  for (std::uint8_t i = 0; i < n_ && k < cap; ++i) {
    const std::int32_t raw = readRaw(cs_[i]);
    last_raw_[i] = raw;
    out[k++] = raw;
  }
  return k;
}

std::uint8_t Ads1220LoadAdc::dataReadyMask() const {
  std::uint8_t mask = 0;
  for (std::uint8_t i = 0; i < n_; ++i)
    if (digitalRead(pins::kLoadAdcDrdy[i]) == LOW) mask |= static_cast<std::uint8_t>(1u << i);
  return mask;
}

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
