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
// UNVERIFIED (Rule 11), to confirm on hardware:
//   * the register values (begin() does an RREG read-back-and-compare, so a
//     missing or mis-wired device makes begin() return false and the node refuse
//     to arm — it will not silently log zeros);
//   * reads are taken on the sample tick (the IntervalTimer timebase), not gated
//     on each device's DRDY falling edge. In continuous-conversion mode this
//     returns the most recent conversion; per-channel DRDY synchronisation for
//     the 5-device case, and SPI-bus arbitration against the main-loop radio,
//     are open questions (#3 / #7) and must be resolved before flight.

#pragma once

#include <cstdint>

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

 private:
  bool configure(std::uint8_t cs);             // RESET, WREG, RREG+compare, START
  std::int32_t readRaw(std::uint8_t cs);       // RDATA -> sign-extended int32

  static constexpr std::uint8_t kMax = kMaxLoadChannels;
  std::uint8_t cs_[kMax];
  std::uint8_t n_;
  std::uint8_t drdy0_;
  const CalibrationStore& cal_;
  std::int32_t last_raw_[kMax] = {0, 0, 0, 0, 0};
  bool ready_ = false;
};

}  // namespace drivers
}  // namespace adis
