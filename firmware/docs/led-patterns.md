# ADIS ADR status LED patterns

One LED on pin 2 (`pins::kStatusLed`) shows the node's state. The pattern is
chosen by `NodeController::led()` (core/node_state.h) and rendered by
`renderLed()` in `src/main.cpp` from the free-running millisecond clock, so the
patterns are deterministic and testable. Each state has a **visually distinct**
pattern — no two look alike at a glance.

Priority when more than one condition holds: **fault → low-battery → state**. A
fault always wins; a low battery shows whenever not in fault, even while idle.

| State / condition | Pattern | Timing (exact) | Looks like |
|-------------------|---------|----------------|------------|
| **Fault** | stutter | toggles every 50 ms (10 Hz) | fast nervous flicker |
| **Low battery** | brief blip | 60 ms on once every 2 s | dark, with a short wink every 2 s |
| **Armed** (ready, no trigger yet) | steady on | continuously on | solid |
| **Logging / Post** (capturing) | fast blink | toggles every 100 ms (5 Hz) | busy, even blink |
| **Time-locked idle** | double blink | on 0–90 ms and 180–270 ms of each 1 s | two quick winks per second |
| **Idle** (not time-locked) | slow blink | toggles every 500 ms (1 Hz) | calm slow blink |

Notes:

- **Fault vs logging** — both blink, but fault is twice as fast (10 Hz vs 5 Hz)
  and ragged; if in doubt, read `status` on the console.
- **Armed vs logging** — armed is *solid*; the moment a trigger fires and the
  node starts streaming to SD it switches to the 5 Hz blink. So "solid → blink"
  is the visual confirmation that a capture started.
- **Time-locked idle vs plain idle** — the double-wink means the disciplined
  timebase is locked (GNSS PPS or the Sync Master beacon); the plain 1 Hz blink
  means it is still free-running on the RTC (Rule 6). Both are "idle, not armed".
- **Low-battery** is mostly-dark on purpose: it draws little current and is
  unmistakable against every other pattern. A low battery also refuses `arm` and
  cleanly stops an in-progress capture (the file is closed first).

These are status indications only. They make **no airworthiness determination**.
