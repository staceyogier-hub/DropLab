// ADIS ADR firmware — app/radio_protocol.h
//
// Encode/decode of LoRa CONTROL packets (arm / trigger / sync / ping). The link
// is control-only; sensor data is never transmitted (Rule 1).
//
// !!! UNVERIFIED PLACEHOLDER LAYOUT !!!
// The real on-wire packet layout is FIXED in SyncMaster.ino (Rule 10) and is
// not present in this repo. The byte layout below is a provisional stand-in so
// the radio path can be wired and compiled; it MUST be replaced, byte-for-byte,
// with the SyncMaster definition once that file is restored, and both ends must
// change together. Do not treat this as the protocol.

#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/radio.h"

namespace adis {
namespace radio {

// Provisional wire size for the placeholder layout: type(1) + seq(4) + utc(8).
constexpr std::size_t kWireSize = 13;

// Encode `p` into `out` (>= kWireSize). Returns bytes written, or 0 if too
// small. UNVERIFIED layout — see header banner.
std::size_t encode(const hal::ControlPacket& p, std::uint8_t* out,
                   std::size_t out_cap);

// Decode `in` into `p`. Returns true on a well-formed packet. UNVERIFIED.
bool decode(const std::uint8_t* in, std::size_t in_len, hal::ControlPacket& p);

}  // namespace radio
}  // namespace adis
