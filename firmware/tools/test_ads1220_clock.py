#!/usr/bin/env python3
"""Gate: the DEFAULT Rev B build never drives the ADS1220 external-clock pin 33.

Rev B wires every ADS1220 CLK pin to ground (R26 = 0 Ohm), so each device runs on
its own internal oscillator and Teensy pin 33 (ADC_CLK_T) is a SPARE. The firmware
driver (src/drivers/ads1220_load_adc.cpp) touches pin 33 ONLY inside
startExternalClock(), which begin() calls solely `if (ext_clock_)`, and
`ext_clock_` is initialised from config::kAds1220ExternalClock. So the single
switch that decides whether pin 33 is driven is that constexpr.

This test compiles the REAL include/config.h twice and checks the switch:
  * default build (no macro)                 -> kAds1220ExternalClock == false
                                                (pin 33 never driven),
  * opt-in  -D ADIS_ADS1220_SHARED_CLOCK      -> kAds1220ExternalClock == true
                                                (the ONLY build that drives it).

It also greps the driver to confirm pin 33 (kLoadAdcClkOut) is referenced only
inside startExternalClock(), so no other code path can drive it. Standard library
only.  python3 tools/test_ads1220_clock.py
"""

import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # firmware/
INCLUDE = os.path.join(ROOT, "include")
DRIVER = os.path.join(ROOT, "src", "drivers", "ads1220_load_adc.cpp")

PROBE = r"""
#include <cstdio>
#include "config.h"
#include "board_pins.h"
int main() {
  std::printf("ext_clock=%d clk_pin=%d\n",
              adis::config::kAds1220ExternalClock ? 1 : 0,
              (int)adis::pins::kLoadAdcClkOut);
  return 0;
}
"""

_fails = 0


def fail(msg):
    global _fails
    _fails += 1
    print("  FAIL: " + msg)


def probe(extra_flags, role=1):
    """Compile+run the probe; return (ext_clock:bool, clk_pin:int)."""
    with tempfile.TemporaryDirectory() as d:
        src = os.path.join(d, "probe.cpp")
        exe = os.path.join(d, "probe")
        with open(src, "w") as fh:
            fh.write(PROBE)
        cmd = (["g++", "-std=gnu++17", "-O2", "-Wall", "-Wextra",
                "-I", INCLUDE, "-D", "ADIS_ROLE=%d" % role]
               + extra_flags + [src, "-o", exe])
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            fail("probe did not compile (%s):\n%s"
                 % (" ".join(extra_flags) or "default", r.stderr.strip()))
            return None
        out = subprocess.run([exe], capture_output=True, text=True).stdout.strip()
    m = re.match(r"ext_clock=(\d) clk_pin=(\d+)", out)
    if not m:
        fail("probe produced unexpected output: %r" % out)
        return None
    return (m.group(1) == "1", int(m.group(2)))


def check_driver_pin33_single_site():
    """pin 33 (kLoadAdcClkOut) must be referenced only inside startExternalClock()."""
    try:
        with open(DRIVER) as fh:
            lines = fh.readlines()
    except OSError as e:
        fail("cannot read driver %s: %s" % (DRIVER, e))
        return
    # Find the body of startExternalClock() by brace matching.
    start = None
    for i, ln in enumerate(lines):
        if "::startExternalClock(" in ln:
            start = i
            break
    body = set()
    if start is not None:
        depth = 0
        seen_open = False
        for j in range(start, len(lines)):
            depth += lines[j].count("{") - lines[j].count("}")
            if "{" in lines[j]:
                seen_open = True
            body.add(j)
            if seen_open and depth == 0:
                break
    offenders = []
    for i, ln in enumerate(lines):
        if "kLoadAdcClkOut" in ln and i not in body:
            # A comment mention is fine; a code reference outside the body is not.
            code = ln.split("//", 1)[0]
            if "kLoadAdcClkOut" in code:
                offenders.append(i + 1)
    check = (start is not None and not offenders)
    if start is None:
        fail("driver has no startExternalClock() — cannot confirm pin-33 gating")
    elif offenders:
        fail("driver references kLoadAdcClkOut in code OUTSIDE startExternalClock() "
             "at line(s): %s" % ", ".join(map(str, offenders)))
    else:
        print("  ok: driver drives kLoadAdcClkOut only inside startExternalClock()")


def main():
    print("ADS1220 clock-pin gate: default build must leave pin 33 undriven")

    d = probe([])
    if d is not None:
        ext, pin = d
        if ext:
            fail("DEFAULT build has kAds1220ExternalClock=true — it would drive "
                 "pin 33; Rev B default must be internal-oscillator (false)")
        else:
            print("  ok: default build kAds1220ExternalClock == false (pin 33 spare)")
        if pin != 33:
            fail("kLoadAdcClkOut is pin %d, expected 33" % pin)
        else:
            print("  ok: the external-clock pin is pin 33 (ADC_CLK_T)")

    o = probe(["-D", "ADIS_ADS1220_SHARED_CLOCK"])
    if o is not None:
        ext, _ = o
        if not ext:
            fail("-D ADIS_ADS1220_SHARED_CLOCK did NOT enable the external clock "
                 "(kAds1220ExternalClock stayed false)")
        else:
            print("  ok: opt-in -D ADIS_ADS1220_SHARED_CLOCK enables it (the ONLY "
                  "build that drives pin 33)")

    check_driver_pin33_single_site()

    print()
    if _fails:
        print("ADS1220 CLOCK-PIN GATE FAILED: %d problem(s)" % _fails)
        return 1
    print("ADS1220 CLOCK-PIN GATE PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
