// ADIS ADR firmware — drivers/rfm95_radio.cpp
//
// SKELETON — see drivers/rfm95_radio.h. begin() brings up the injected SPI bus
// and the module's GPIO (this is documented Arduino/Teensy-core API, not invented
// registers, Rule 11). The SX127x register sequence is NOT written here: begin()
// reports "not ready" so the link stays inert until the physical layer is written
// against the datasheet / a pinned library.
#include "drivers/rfm95_radio.h"

#if defined(ARDUINO)

#include <Arduino.h>

namespace adis {
namespace drivers {

bool Rfm95Radio::begin() {
  // Deselect and idle the module BEFORE the bus is started, so no device can
  // drive MISO during start-up (reset is active-low, so RST idles high).
  pinMode(cs_, OUTPUT);
  digitalWrite(cs_, HIGH);
  pinMode(rst_, OUTPUT);
  digitalWrite(rst_, HIGH);
  pinMode(irq_, INPUT);

  // On SPI1 the default MISO1 is pin 1 (the GNSS serial TX), so the node moves it
  // to pin 39; the Sync Master keeps the primary-bus default (pin 12) via -1.
  if (miso_pin_ >= 0) spi_.setMISO(static_cast<std::uint8_t>(miso_pin_));
  spi_.begin();

  // TODO(SX127x): pulse RST, verify RegVersion, set LoRa mode, frequency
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
