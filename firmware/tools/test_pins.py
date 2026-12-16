#!/usr/bin/env python3
"""Host test: every firmware pin constant vs the authoritative KiCad CSVs.

For each board it:
  1. derives net -> Teensy pin from the connection CSV (tools/pins_from_csv.py,
     using the J1/J2 socket maps), and
  2. reads net -> pin the firmware assigns, from the *compiled* constants in
     include/board_pins.h (via tools/dump_pins.cpp), then
  3. fails, naming the net, on any of:
       - a net whose firmware pin != the CSV pin,
       - a CSV signal net the firmware declares no constant for,
       - a firmware net that is not a signal net in the CSV,
       - two different nets mapped to the same pin in one board's build (4f).

Standard library only.  python3 tools/test_pins.py
"""

import os
import subprocess
import sys

import pins_from_csv  # same directory

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # firmware/
HW = os.path.join(ROOT, "hardware")
DUMP_SRC = os.path.join(ROOT, "tools", "dump_pins.cpp")

BOARDS = {
    "node": os.path.join(HW, "ADR_carrier_connections.csv"),
    "master": os.path.join(HW, "SyncMaster_connections.csv"),
}

_fails = 0


def fail(msg):
    global _fails
    _fails += 1
    print("  FAIL: " + msg)


def build_and_run_dump():
    """Compile dump_pins.cpp and return {board: {net: pin}}.

    A build failure is a test failure (the firmware cannot even name a net's
    pin), reported with the compiler diagnostics.
    """
    exe = os.path.join(ROOT, ".pio_dump_pins")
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
        fw.setdefault(board, {})[net] = int(pin)
    return fw


def check_injective(board, mapping, source):
    """4f: no pin appears under two different net names in one build."""
    by_pin = {}
    for net, pin in mapping.items():
        by_pin.setdefault(pin, []).append(net)
    for pin, nets in sorted(by_pin.items()):
        if len(nets) > 1:
            fail(f"[{board}/{source}] pin {pin} is shared by nets: {', '.join(sorted(nets))}")


def check_board(board, csv_path, fw_pins):
    print(f"\n== {board} ({os.path.basename(csv_path)}) ==")
    csv_pins = pins_from_csv.signal_nets(csv_path)

    # Injectivity on both sides (4f).
    check_injective(board, csv_pins, "csv")
    check_injective(board, fw_pins, "firmware")

    # Every net the firmware names must be a real signal net on this board...
    for net, pin in sorted(fw_pins.items()):
        if net not in csv_pins:
            fail(f"[{board}] firmware names net {net} (pin {pin}) that the CSV "
                 f"does not place on a Teensy GPIO")

    # ...and every CSV signal net must have a matching firmware constant.
    width = max((len(n) for n in csv_pins), default=4)
    for net in sorted(csv_pins, key=lambda n: csv_pins[n]):
        csv_pin = csv_pins[net]
        fw_pin = fw_pins.get(net)
        if fw_pin is None:
            fail(f"[{board}] no firmware constant for net {net} (CSV pin {csv_pin})")
            print(f"  {net:<{width}}  csv={csv_pin:<3} firmware=--  MISSING")
        elif fw_pin != csv_pin:
            fail(f"[{board}] net {net}: firmware pin {fw_pin} != CSV pin {csv_pin}")
            print(f"  {net:<{width}}  csv={csv_pin:<3} firmware={fw_pin:<3} MISMATCH")
        else:
            print(f"  {net:<{width}}  csv={csv_pin:<3} firmware={fw_pin:<3} ok")


def main():
    print("pin cross-check: firmware constants vs KiCad connection lists")
    for board, path in BOARDS.items():
        if not os.path.exists(path):
            fail(f"connection CSV missing: {path}")
    fw = build_and_run_dump()
    if fw is not None:
        for board, path in BOARDS.items():
            check_board(board, path, fw.get(board, {}))

    print()
    if _fails:
        print(f"PIN CHECK FAILED: {_fails} problem(s)")
        return 1
    print("ALL PIN CHECKS PASSED (both boards)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
