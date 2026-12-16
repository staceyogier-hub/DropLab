// ADIS ADR firmware — core/ads1220.h
//
// Framework-free ADS1220 load-link ADC helpers: SPI command encoders, the
// register configuration for our load-link setup, 24-bit two's-complement
// decoding and the data-format maths. No Arduino, no SPI here — the Teensy glue
// is in drivers/ads1220_load_adc.cpp — so all of this is host-unit-tested
// (Rule 9) and the datasheet-derived constants are pinned by test_ads1220.
//
// Source: TI ADS1220 datasheet SBAS501D section 8.6, supplied as register
// detail by the hardware owner. Treat the register values as **UNVERIFIED**
// until read back from a real device on the bench (the driver's begin() does an
// RREG read-back-and-compare for exactly this reason) and re-checked against the
// datasheet PDF (Rule 11).
//
//   SPI: mode 1 only (CPOL=0, CPHA=1); min SCLK period 150 ns.
//   Commands: RESET 0x06, START/SYNC 0x08, POWERDOWN 0x02, RDATA 0x10,
//             RREG 0010 rrnn, WREG 0100 rrnn  (rr = start register, nn = n-1).
//   After RESET wait >= 50 us + 32 modulator clock periods; all regs reset 0x00.

#pragma once

#include <cstdint>

namespace adis {
namespace ads1220 {

// --- Stand-alone SPI commands ---
constexpr std::uint8_t kCmdReset = 0x06;
constexpr std::uint8_t kCmdStartSync = 0x08;
constexpr std::uint8_t kCmdPowerdown = 0x02;
constexpr std::uint8_t kCmdRdata = 0x10;

// RREG/WREG command byte: opcode | (start_reg<<2) | (count-1).
//   RREG opcode 0x20 (0010 ....), WREG opcode 0x40 (0100 ....).
constexpr std::uint8_t cmdRreg(std::uint8_t start_reg, std::uint8_t count) {
  return static_cast<std::uint8_t>(0x20u | ((start_reg & 0x03u) << 2) |
                                   ((count - 1u) & 0x03u));
}
constexpr std::uint8_t cmdWreg(std::uint8_t start_reg, std::uint8_t count) {
  return static_cast<std::uint8_t>(0x40u | ((start_reg & 0x03u) << 2) |
                                   ((count - 1u) & 0x03u));
}

// --- Register configuration for the load-link setup (SBAS501D 8.6) ---
// Reg0 0x0E : MUX 0000 (AIN0/AIN1) | GAIN 111 (128) | PGA_BYPASS 0 (PGA enabled)
// Reg1 0xD4 : DR 110 (2000 SPS, turbo) | MODE 10 (turbo) | CM 1 (continuous)
//             | TS 0 | BCS 0
// Reg2 0x40 : VREF 01 (external, REFP0/REFN0) | 50/60 00 | PSW 0 | IDAC 000
// Reg3 0x00 : I1MUX 000 | I2MUX 000 | DRDYM 0 | reserved 0
constexpr std::uint8_t kReg0 = 0x0E;
constexpr std::uint8_t kReg1 = 0xD4;
constexpr std::uint8_t kReg2 = 0x40;
constexpr std::uint8_t kReg3 = 0x00;
constexpr std::uint8_t kConfig[4] = {kReg0, kReg1, kReg2, kReg3};

constexpr double kGain = 128.0;         // from GAIN 111
constexpr std::int32_t kFullScale = 1 << 23;  // 2^23 (24-bit signed full scale)

// Combine 3 MSB-first data bytes into a sign-extended 24-bit two's-complement
// value (bit 23 is the sign).
inline std::int32_t rawFromBytes(std::uint8_t b0, std::uint8_t b1,
                                 std::uint8_t b2) {
  std::uint32_t u = (static_cast<std::uint32_t>(b0) << 16) |
                    (static_cast<std::uint32_t>(b1) << 8) |
                    static_cast<std::uint32_t>(b2);
  if (u & 0x00800000u) u |= 0xFF000000u;  // sign-extend bit 23
  return static_cast<std::int32_t>(u);
}

// Volts per LSB for the given reference and gain: (2 * VREF / gain) / 2^24.
inline double voltsPerCount(double vref, double gain) {
  return (2.0 * vref / gain) / 16777216.0;  // 2^24
}

// Convert a raw count to the differential input voltage (before any load
// calibration — the kN conversion is CalibrationStore's job, Rule 8).
inline double countsToVolts(std::int32_t raw, double vref, double gain) {
  return static_cast<double>(raw) * voltsPerCount(vref, gain);
}

}  // namespace ads1220
}  // namespace adis
