// ADIS ADR firmware — app/bus_guard.h
//
// Debug-build guard for the SPI/SPI1 bus split (open question #7, resolved): once
// sampling is running the sampling interrupt OWNS the SPI bus (ADXL375,
// ISM330DHCX, every ADS1220), so NO main-loop code may touch SPI. The radio is on
// SPI1 and the SD card on SDIO, so there is no such main-loop SPI site today; this
// guards a future driver from regressing the split.
//
// Any main-loop SPI transaction must call ADIS_ASSERT_MAIN_LOOP_SPI() first; in a
// debug build (-D ADIS_DEBUG) that traps when the sampling interrupt owns the bus.
// Inert in release builds (no env defines ADIS_DEBUG by default).

#pragma once

namespace adis {

// True once the sampling scheduler is running (the ISR owns SPI). Set by the node
// entry point right after the scheduler starts; sensor CONFIGURATION happens
// before that, from the main loop with the sampling interrupt not yet running.
inline bool& samplingOwnsSpi() {
  static bool owns = false;
  return owns;
}

}  // namespace adis

#if defined(ADIS_DEBUG)
#include <cassert>
#define ADIS_ASSERT_MAIN_LOOP_SPI() assert(!::adis::samplingOwnsSpi())
#else
#define ADIS_ASSERT_MAIN_LOOP_SPI() ((void)0)
#endif
