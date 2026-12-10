// ADIS ADR firmware — hal/radio.h
// RFM95W LoRa CONTROL link interface. No Arduino, no register values.
//
// The link carries ONLY arm / trigger / sync / ping control packets. Sensor
// data is NEVER transmitted (Rule 1).
#pragma once

#include <cstdint>

namespace adis {
namespace hal {

enum class ControlType : std::uint8_t {
  Unknown = 0,
  Arm = 1,
  Trigger = 2,
  Sync = 3,
  Ping = 4,
};

// UNVERIFIED — PLACEHOLDER decoded view. The real on-wire control/sync packet
// layout is fixed in SyncMaster.ino and MUST be copied verbatim once that file
// is available (Rule 10). Byte-level (de)serialisation lives in the
// radio_protocol module against the real SyncMaster definition.
struct ControlPacket {
  ControlType type = ControlType::Unknown;
  double utc = 0.0;       // present for Sync; UTC seconds
  std::uint32_t seq = 0;  // sequence / nonce (shape UNVERIFIED)
};

class IRadio {
 public:
  virtual ~IRadio() = default;
  virtual bool begin() = 0;
  virtual bool poll() = 0;                       // service the radio
  virtual bool receive(ControlPacket& out) = 0;  // true if a packet was decoded
  virtual bool sendControl(const ControlPacket& p) = 0;  // control only (Rule 1)
};

}  // namespace hal
}  // namespace adis
