// ADIS ADR firmware — drivers/ads1220_load_adc.h
//
// Concrete hal::ILoadAdc for one or more ADS1220 load-link ADCs on the shared
// SPI bus (SPI mode 1). One instance fronts up to kMaxLoadChannels devices, each
// on its own chip-select (board_pins.h: CS 14/16/17/20/21). Each device is
// configured per core/ads1220.h (2000 SPS turbo, gain 128, external ratiometric
// reference) and read as a 24-bit two's-complement conversion, converted to kN
// through the CalibrationStore (Rule 8 — raw counts stay the calibrated unit of
// record; the scale lives on the SD card, not in this driver).
//
// Sample timing (open question #3, RESOLVED — see CLAUDE.md): on force nodes the
// DRDY falling edge is the sample clock; the sampler reads on that edge, not on an
// IntervalTimer tick. In the preferred 5-channel mode a common external clock
// (board_pins::kLoadAdcClkOut, FlexPWM) drives all devices and channel-0 DRDY is
// the shared sample clock — readAllRaw() reads all five in that one interrupt.
// dataReadyMask() backs the once-a-second data-ready cross-check that flags rows
// and raises a fault if a channel falls out of step (core/channel_sync.h).
//
// UNVERIFIED (Rule 11), to confirm on hardware:
//   * the register values (begin() does an RREG read-back-and-compare, so a
//     missing or mis-wired device makes begin() return false and the node refuse
//     to arm — it will not silently log zeros);
//   * the external-clock frequency range, CLK-pin availability on the Olimex
//     BB-ADS1220, and all pin choices (CLK 33, DRDY 15/23/24/25/28);
//   * whether the ADS1220 needs a REGISTER SETTING to accept an external clock —
//     an open datasheet question; NONE is written here (not guessed, Rule 11).

#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"              // clock-source flag, reset delay
#include "core/sample_record.h"  // kMaxLoadChannels
#include "hal/sensors.h"

namespace adis {

class CalibrationStore;  // counts -> kN (Rule 8)

namespace drivers {

class Ads1220LoadAdc : public hal::ILoadAdc {
 public:
  // cs_pins[0..n): chip-selects of the n devices; drdy0: DRDY of the primary
  // device (CS cs_pins[0]). `cal` must outlive this driver.
  Ads1220LoadAdc(const std::uint8_t* cs_pins, std::uint8_t n,
                 std::uint8_t drdy0, const CalibrationStore& cal);

  bool begin() override;                       // configure every device
  std::uint8_t channels() const override { return n_; }
  bool read(std::uint8_t channel, float& kN) override;

  // Most recent raw count on `channel` (for the console `cal zero <ch>`).
  std::int32_t lastRaw(std::uint8_t channel) const;

  // Read every active channel's latest conversion in one pass (called from the
  // channel-0 DRDY interrupt in external-clock mode). Writes up to `cap` raw
  // counts and returns the number written (== channels()).
  std::size_t readAllRaw(std::int32_t* out, std::size_t cap);

  // Bitmask of devices currently asserting DRDY (bit i for channel i), read from
  // the per-device DRDY pins (board_pins::kLoadAdcDrdy). Backs the once-a-second
  // data-ready cross-check (open question #3). UNVERIFIED wiring.
  std::uint8_t dataReadyMask() const;

  bool externalClock() const { return ext_clock_; }

 private:
  bool configure(std::uint8_t cs);             // RESET, WREG, RREG+compare, START
  std::int32_t readRaw(std::uint8_t cs);       // RDATA -> sign-extended int32
  void startExternalClock();                   // FlexPWM common clock (kLoadAdcClkOut)

  static constexpr std::uint8_t kMax = kMaxLoadChannels;
  std::uint8_t cs_[kMax];
  std::uint8_t n_;
  std::uint8_t drdy0_;
  const CalibrationStore& cal_;
  std::int32_t last_raw_[kMax] = {0, 0, 0, 0, 0};
  bool ready_ = false;
  bool ext_clock_ = config::kAds1220ExternalClock;
};

}  // namespace drivers
}  // namespace adis
