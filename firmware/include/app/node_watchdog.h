// ADIS ADR firmware — app/node_watchdog.h
//
// Thin wrapper over the Teensy 4.1 (i.MX RT1062) WDOG1 hardware watchdog: if the
// main loop stalls and does not feed it within the timeout, the chip resets, and
// the node re-arms onto a fresh file on the next boot (core/node_state.h). The
// stall-detection TIMING is modelled and host-tested by core/watchdog.h
// (StallDetector); this is the hardware that performs the actual reset.
//
// Teensy-only. The timeout logic is sound and tested; the register programming
// is built against the vendor register map (imxrt.h) but has NOT been verified
// on hardware this session — see the UNVERIFIED note in the .cpp.

#pragma once

#include <cstdint>

namespace adis {

// Enable WDOG1 with a reset timeout of ~timeout_ms (rounded up to 0.5 s steps,
// the WDOG1 resolution). Call once in setup(). WDE is write-once, so the
// watchdog cannot be disabled afterwards except by a reset.
void watchdogBegin(std::uint32_t timeout_ms);

// Service (pet) the watchdog. Call every main-loop iteration.
void watchdogFeed();

}  // namespace adis
