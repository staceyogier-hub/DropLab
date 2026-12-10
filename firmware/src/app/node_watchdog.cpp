// ADIS ADR firmware — app/node_watchdog.cpp
//
// UNVERIFIED (Rule 11/12): this programs the i.MX RT1062 WDOG1 using the
// register names and bit macros DEFINED in the Teensy core's imxrt.h (so the
// identifiers are the vendor's, not invented): WDOG1_WCR / WDOG1_WSR,
// WDOG_WCR_WDE (enable, write-once), WDOG_WCR_WT(n) (timeout = (n+1)*0.5 s),
// WDOG_WCR_SRS / WDOG_WCR_WDA (held high so this configuring write does not
// itself assert a reset), and the documented service sequence (0x5555, 0xAAAA).
// The timeout logic is host-tested via core/watchdog.h, but this register
// sequence has NOT been run on hardware in this session; confirm on the bench
// (a deliberate busy-loop in loop() must reset the board within the timeout)
// before relying on it.
#include "app/node_watchdog.h"

#if defined(ARDUINO)

#include <Arduino.h>  // pulls in imxrt.h (WDOG1_* / WDOG_WCR_* definitions)

namespace adis {

void watchdogBegin(std::uint32_t timeout_ms) {
  // WDOG1 timeout field WT encodes (WT + 1) * 0.5 s; clamp to its 0..255 range.
  std::uint32_t half_steps = (timeout_ms + 499u) / 500u;  // round up to 0.5 s
  if (half_steps < 1u) half_steps = 1u;
  if (half_steps > 256u) half_steps = 256u;
  const std::uint16_t wt = static_cast<std::uint16_t>(half_steps - 1u);

  // Enable (WDE). Keep SRS and WDA set so configuring the register does not
  // assert a software/external reset right now. WDE is write-once.
  WDOG1_WCR = static_cast<std::uint16_t>(WDOG_WCR_WT(wt) | WDOG_WCR_WDE |
                                         WDOG_WCR_SRS | WDOG_WCR_WDA);
  (void)WDOG1_WCR;  // read-back so the configuring write posts
}

void watchdogFeed() {
  // Refresh: the service register must see 0x5555 then 0xAAAA.
  WDOG1_WSR = 0x5555;
  WDOG1_WSR = 0xAAAA;
}

}  // namespace adis

#endif  // ARDUINO
