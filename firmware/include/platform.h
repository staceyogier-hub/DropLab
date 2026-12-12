// ADIS ADR firmware — platform.h
//
// Platform placement attributes. On the Teensy, large buffers go in OCRAM
// (RAM2) via DMAMEM so they do not crowd the DTCM (RAM1) that holds the stack
// and fast variables; hot ISR code can go in ITCM via FASTRUN. On the host
// these are no-ops. Only Teensy translation units include this header.
#pragma once

#if defined(ARDUINO)
#include <Arduino.h>
#define ADIS_DMAMEM DMAMEM
#define ADIS_FASTRUN FASTRUN
#else
#define ADIS_DMAMEM
#define ADIS_FASTRUN
#endif
