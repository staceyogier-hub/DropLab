// ADIS ADR firmware — drivers/rfm95_radio.h
//
// Concrete hal::IRadio for the RFM95W (SX127x) 915 MHz LoRa module. CONTROL
// frames only (Rule 1). The module is on a DIFFERENT SPI bus on each board:
//   * ADR carrier (node): SPI1  (MOSI1 26 / SCK1 27 / MISO1 39), on its own bus
//     so radio traffic never contends with the sampled-sensor bus (SPI);
//   * Sync Master:        SPI   (MOSI 11 / MISO 12 / SCK 13), the primary bus —
//     the console samples nothing, so there is no bus to keep clear.
// The bus object and the CS/RST/INT pins are injected at construction, so the
// same driver serves both boards and the wiring stays in board_pins.h.
//
// SKELETON (Rule 11): begin() sets up the SPI bus + GPIO (deselect CS, idle RST,
// select MISO), but the SX127x REGISTER init (frequency, spreading factor,
// bandwidth, coding rate, TX power, FIFO/IRQ handling) is NOT written here — it
// must be implemented against the SX1276 datasheet or a pinned LoRa library
// (e.g. RadioHead's RH_RF95), not guessed. Until then begin() returns false and
// the link is inert. The LINK behaviour (framing, CRC-16, dedup, roll-call) is
// complete and host-tested in core/control_packet.h + core/radio_link.h; only
// this physical layer is outstanding. Frequency / TX power / duty cycle come
// from config.h (Australian 915 MHz class-licence defaults, marked for
// confirmation).

#pragma once

#include <cstddef>
#include <cstdint>

#if defined(ARDUINO)
#include <SPI.h>
#endif

#include "hal/radio.h"

namespace adis {
namespace drivers {

class Rfm95Radio : public hal::IRadio {
 public:
#if defined(ARDUINO)
  // spi:      the bus this board wires the module to (SPI1 on the node, SPI on
  //           the Sync Master).
  // cs/rst/irq: the module's chip-select, reset and DIO0 interrupt pins.
  // miso_pin: MISO pin to select on that bus, or -1 to keep the bus default.
  //           The node MUST pass 39: the SPI1 default MISO1 is pin 1, which is
  //           the GNSS serial TX pin. The Sync Master's primary-bus default MISO
  //           is already pin 12, so it passes -1.
  Rfm95Radio(SPIClass& spi, std::uint8_t cs, std::uint8_t rst, std::uint8_t irq,
             int miso_pin = -1)
      : spi_(spi), cs_(cs), rst_(rst), irq_(irq), miso_pin_(miso_pin) {}
#endif

  bool begin() override;
  bool poll() override;
  bool receive(std::uint8_t* buf, std::size_t cap, std::size_t& len) override;
  bool send(const std::uint8_t* buf, std::size_t len) override;

  bool ready() const { return ready_; }

 private:
#if defined(ARDUINO)
  SPIClass& spi_;
  std::uint8_t cs_;
  std::uint8_t rst_;
  std::uint8_t irq_;
  int miso_pin_;
#endif
  bool ready_ = false;  // true once the SX127x init is implemented + succeeds
};

}  // namespace drivers
}  // namespace adis
