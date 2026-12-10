// ADIS ADR firmware — drivers/rfm95_radio.cpp
//
// SKELETON — see drivers/rfm95_radio.h. The SX127x register sequence is not
// invented here (Rule 11); begin() reports "not ready" so the link stays inert
// until the physical layer is written against the datasheet / a pinned library.
#include "drivers/rfm95_radio.h"

#if defined(ARDUINO)

namespace adis {
namespace drivers {

bool Rfm95Radio::begin() {
  // TODO(SX127x): reset via RST 36, verify RegVersion, set LoRa mode, frequency
  // (config::kLoraFrequencyHz), modem config, TX power (config::kLoraTxPowerDbm),
  // and enable RX. Until implemented, report not-ready (Rule 11/12).
  ready_ = false;
  return ready_;
}

bool Rfm95Radio::poll() { return false; }

bool Rfm95Radio::receive(std::uint8_t*, std::size_t, std::size_t& len) {
  len = 0;
  return false;
}

bool Rfm95Radio::send(const std::uint8_t*, std::size_t) { return false; }

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
