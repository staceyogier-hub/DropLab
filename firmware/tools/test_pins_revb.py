#!/usr/bin/env python3
"""Host test: every firmware NODE pin constant vs the authoritative Rev B pinmap.

Rev B (12 Dec 2026) re-issued the carrier connection lists. The Teensy pin
numbers did not move, but the KiCad net names changed (GNSS_TXD/RXD, DRDY1..5,
CS_LOAD1..5, ADC_CLK_T) and two new signals were added (CHG_STAT pin 4,
DOCK_DET pin 8). The authoritative source is the KiCad export
`hardware/ADR_RevB_teensy_pinmap.csv` (columns: teensy_pin,socket_pad,net),
which already gives the final Teensy-pin -> net mapping (no socket decode needed).

This gate:
  1. reads net -> Teensy pin straight from the Rev B pinmap CSV (signal nets
     only; power rails and unconnected pads are excluded);
  2. reads net -> pin the firmware assigns, from the *compiled* constants in
     include/board_pins.h (via tools/dump_pins.cpp, board "node_revb"); then
  3. FAILS, naming the net, on any of:
       - a node firmware net whose pin != the Rev B pinmap pin,
       - a node firmware net absent from the Rev B pinmap,
       - a Rev B pinmap signal net that the node firmware neither claims nor
         explicitly excuses (KNOWN_NON_NODE) — so a newly-added signal cannot
         slip through unnoticed,
       - two firmware nets mapped to the same pin.

The Rev A gate (tools/test_pins.py, boards "node"/"master") is left unchanged and
still runs; this file is the Rev B counterpart. Standard library only.

    python3 tools/test_pins_revb.py
"""

import csv
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # firmware/
PINMAP = os.path.join(ROOT, "hardware", "ADR_RevB_teensy_pinmap.csv")
DUMP_SRC = os.path.join(ROOT, "tools", "dump_pins.cpp")
BOARD = "node_revb"

# Rev B pinmap signal nets that are present on the carrier but are NOT driven by
# the ADR NODE firmware. The UI_* lines are the Sync Master console's controls
# (ARM/TRIG/LED/OUT on pins 29..32); the node image never touches them. Listing
# them here is a conscious waiver, so any OTHER unclaimed signal fails the gate.
KNOWN_NON_NODE = {"UI_ARM", "UI_TRIG", "UI_LED", "UI_OUT"}

_fails = 0


def fail(msg):
    global _fails
    _fails += 1
    print("  FAIL: " + msg)


def read_pinmap(path):
    """Return {net: teensy_pin} for signal nets in the Rev B pinmap CSV.

    Rows whose teensy_pin is not an integer (GND/3V3/VIN rails) and nets that are
    unconnected pads are excluded — they are not signals the firmware drives.
    """
    signals = {}
    with open(path, newline="") as fh:
        reader = csv.DictReader(fh)
        required = {"teensy_pin", "net"}
        if reader.fieldnames is None or not required.issubset(reader.fieldnames):
            raise ValueError("%s: expected columns teensy_pin,...,net; got %s"
                             % (path, reader.fieldnames))
        for r in reader:
            pin_tok = (r["teensy_pin"] or "").strip()
            net = (r["net"] or "").strip()
            if not pin_tok.isdigit():
                continue  # GND / 3V3 / VIN power rails
            if not net or net.startswith("unconnected"):
                continue
            pin = int(pin_tok)
            if net in signals and signals[net] != pin:
                raise ValueError("pinmap net %r on two pins %d and %d"
                                 % (net, signals[net], pin))
            signals[net] = pin
    return signals


def build_and_run_dump():
    """Compile dump_pins.cpp and return {net: pin} for the node_revb board."""
    exe = os.path.join(ROOT, ".pio_dump_pins_revb")
    cmd = ["g++", "-std=gnu++17", "-O2", "-Wall", "-Wextra",
           "-I", os.path.join(ROOT, "include"), DUMP_SRC, "-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        fail("dump_pins.cpp did not compile (firmware missing a pin constant?):\n"
             + r.stderr.strip())
        return None
    out = subprocess.run([exe], capture_output=True, text=True).stdout
    try:
        os.remove(exe)
    except OSError:
        pass
    fw = {}
    for line in out.splitlines():
        board, net, pin = line.split()
        if board == BOARD:
            fw[net] = int(pin)
    return fw


def check_injective(mapping):
    by_pin = {}
    for net, pin in mapping.items():
        by_pin.setdefault(pin, []).append(net)
    for pin, nets in sorted(by_pin.items()):
        if len(nets) > 1:
            fail("[%s] pin %d is shared by nets: %s"
                 % (BOARD, pin, ", ".join(sorted(nets))))


def main():
    print("Rev B pin cross-check: firmware constants vs ADR_RevB_teensy_pinmap.csv")
    if not os.path.exists(PINMAP):
        fail("Rev B pinmap missing: %s" % PINMAP)
        print("\nREV B PIN CHECK FAILED")
        return 1

    pinmap = read_pinmap(PINMAP)
    fw = build_and_run_dump()
    if fw is None:
        print("\nREV B PIN CHECK FAILED")
        return 1

    check_injective(fw)

    width = max((len(n) for n in pinmap), default=4)

    # Every node firmware net must match the Rev B pinmap exactly.
    for net in sorted(fw, key=lambda n: fw[n]):
        fw_pin = fw[net]
        map_pin = pinmap.get(net)
        if map_pin is None:
            fail("[%s] firmware names net %s (pin %d) that the Rev B pinmap does "
                 "not list as a signal" % (BOARD, net, fw_pin))
            print("  %-*s  firmware=%-3d pinmap=--  MISSING-IN-PINMAP" % (width, net, fw_pin))
        elif fw_pin != map_pin:
            fail("[%s] net %s: firmware pin %d != Rev B pinmap pin %d"
                 % (BOARD, net, fw_pin, map_pin))
            print("  %-*s  firmware=%-3d pinmap=%-3d MISMATCH" % (width, net, fw_pin, map_pin))
        else:
            print("  %-*s  firmware=%-3d pinmap=%-3d ok" % (width, net, fw_pin, map_pin))

    # Every Rev B pinmap signal net must be claimed by the firmware, or be an
    # explicit non-node waiver (the Sync Master UI lines on the shared carrier).
    for net in sorted(pinmap, key=lambda n: pinmap[n]):
        if net in fw:
            continue
        if net in KNOWN_NON_NODE:
            print("  %-*s  pinmap=%-3d (not node firmware: Sync Master UI)"
                  % (width, net, pinmap[net]))
            continue
        fail("[%s] Rev B pinmap signal net %s (pin %d) is not claimed by the node "
             "firmware and is not a known non-node signal" % (BOARD, net, pinmap[net]))

    print()
    if _fails:
        print("REV B PIN CHECK FAILED: %d problem(s)" % _fails)
        return 1
    print("ALL REV B PIN CHECKS PASSED (node vs ADR_RevB_teensy_pinmap.csv)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
