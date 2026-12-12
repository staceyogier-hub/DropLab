// ADIS ADR firmware — hal/radio.h
// RFM95W 915 MHz LoRa CONTROL link interface. No Arduino, no register values.
//
// The link carries ONLY control frames (arm / trigger / sync / ping /
// ping-reply). Sensor data is NEVER transmitted over it (Rule 1). Frames are
// opaque bytes at this layer; the on-wire layout and the (de)serialisers live in
// core/control_packet.h and the link logic in core/radio_link.h, both of which
// are framework-free and host-tested.
#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {
namespace hal {

class IRadio {
 public:
  virtual ~IRadio() = default;
  virtual bool begin() = 0;
  virtual bool poll() = 0;  // service the radio (receive into an internal queue)

  // Copy the next received control frame into buf[cap]; set len and return true
  // if one was available, false if the queue was empty.
  virtual bool receive(std::uint8_t* buf, std::size_t cap, std::size_t& len) = 0;

  // Transmit one control frame (control only — Rule 1).
  virtual bool send(const std::uint8_t* buf, std::size_t len) = 0;
};

}  // namespace hal
}  // namespace adis
