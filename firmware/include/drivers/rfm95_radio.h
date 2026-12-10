// ADIS ADR firmware — drivers/rfm95_radio.h
//
// Concrete hal::IRadio for the RFM95W (SX127x) 915 MHz LoRa module on the shared
// SPI bus (CS 38 / INT 37 / RST 36). CONTROL frames only (Rule 1).
//
// SKELETON (Rule 11): the SX127x register init (frequency, spreading factor,
// bandwidth, coding rate, TX power, FIFO/IRQ handling) is NOT written here — it
// must be implemented against the SX1276 datasheet or a pinned LoRa library
// (e.g. RadioHead's RH_RF95), not guessed. Until then begin() returns false and
// the link is inert, exactly like the other sensor drivers. The LINK behaviour
// (framing, CRC-16, dedup, roll-call) is complete and host-tested in
// core/control_packet.h + core/radio_link.h; only this physical layer is
// outstanding. Frequency / TX power / duty cycle come from config.h (Australian
// 915 MHz class-licence defaults, marked for confirmation).

#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/radio.h"

namespace adis {
namespace drivers {

class Rfm95Radio : public hal::IRadio {
 public:
  bool begin() override;
  bool poll() override;
  bool receive(std::uint8_t* buf, std::size_t cap, std::size_t& len) override;
  bool send(const std::uint8_t* buf, std::size_t len) override;

  bool ready() const { return ready_; }

 private:
  bool ready_ = false;  // true once the SX127x init is implemented + succeeds
};

}  // namespace drivers
}  // namespace adis
