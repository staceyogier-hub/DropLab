// ADIS ADR firmware — core/lora_airtime.h
//
// LoRa time-on-air (packet airtime) from the Semtech formula (SX127x datasheet
// / AN1200.13). Framework-free and constexpr, so the configured airtime is a
// compile-time constant and is host-tested in test_radio. The Sync Master stamps
// the transmit epoch as late as possible before sending; the node subtracts this
// airtime on receive so the beacon marks the correct instant (Rule 6).

#pragma once

namespace adis {
namespace lora {

constexpr long ceilDiv(long a, long b) { return (a + b - 1) / b; }

// Time on air, milliseconds.
//   sf              : spreading factor (7..12)
//   bw_hz           : bandwidth in Hz (e.g. 125000)
//   cr_denom        : coding-rate denominator 5..8 for 4/5..4/8 (the "CR+4" term)
//   payload_bytes   : PHY payload length
//   preamble_syms   : programmed preamble symbols (RadioHead default 8)
//   explicit_header : true for the explicit header (IH=0)
//   crc_on          : true if the payload CRC is enabled
//   low_dr_opt      : low-data-rate optimize (DE); required at SF11/12 on BW125
constexpr double timeOnAirMs(int sf, double bw_hz, int cr_denom,
                             int payload_bytes, int preamble_syms,
                             bool explicit_header, bool crc_on,
                             bool low_dr_opt) {
  const double two_pow_sf = static_cast<double>(1u << sf);
  const double tsym_ms = two_pow_sf / bw_hz * 1000.0;
  const double tpreamble = (static_cast<double>(preamble_syms) + 4.25) * tsym_ms;
  const int de = low_dr_opt ? 1 : 0;
  const int ih = explicit_header ? 0 : 1;
  const int crc = crc_on ? 1 : 0;
  const long num = 8L * payload_bytes - 4L * sf + 28 + 16 * crc - 20 * ih;
  const long den = 4L * (sf - 2 * de);
  const long extra = num > 0 ? ceilDiv(num, den) * cr_denom : 0;
  const double payload_syms = 8.0 + static_cast<double>(extra);
  return tpreamble + payload_syms * tsym_ms;
}

}  // namespace lora
}  // namespace adis
