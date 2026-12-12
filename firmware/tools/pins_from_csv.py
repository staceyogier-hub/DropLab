#!/usr/bin/env python3
"""Derive a net -> Teensy 4.1 pin table from a KiCad connection list.

The connection CSV has columns:  net,ref,part,pin

Only the two Teensy socket rows carry the pin-number-to-GPIO mapping. Every
other part (breakouts, connectors, passives) is ignored for the purpose of the
pin map -- we only care which Teensy GPIO a net lands on.

Teensy 4.1 socket maps (authoritative, from the hardware owner):

  J1 (Teensy4.1_LEFT), socket pin 1..24:
     GND, 0,1,2,3,4,5,6,7,8,9,10,11,12, 3V3, 24,25,26,27,28,29,30,31,32
  J2 (Teensy4.1_RIGHT), socket pin 1..24:
     VIN, GND, 3V3, 23,22,21,20,19,18,17,16,15,14,13, GND, 41,40,39,38,37,36,35,34,33

So "CS_LOAD,J2,Teensy4.1_RIGHT,13" -> net CS_LOAD is on Teensy GPIO 14.

Standard library only. Importable (net_to_pin / signal_nets) and runnable:

    python3 tools/pins_from_csv.py hardware/ADR_carrier_connections.csv
"""

from __future__ import annotations

import csv
import sys

# Socket pin (1-based) -> GPIO number, or a power-rail name for non-GPIO pins.
# Index 0 is unused so the list index equals the printed socket pin number.
LEFT = [
    None,
    "GND", 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
    "3V3", 24, 25, 26, 27, 28, 29, 30, 31, 32,
]
RIGHT = [
    None,
    "VIN", "GND", "3V3", 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13,
    "GND", 41, 40, 39, 38, 37, 36, 35, 34, 33,
]

TEENSY_PARTS = {"Teensy4.1_LEFT": LEFT, "Teensy4.1_RIGHT": RIGHT}

# Power/ground rails are not signal pins; they legitimately appear on many
# socket positions, so they are reported separately and never range-checked.
RAILS = {"GND", "3V3", "VIN"}


def _socket_token(part: str, socket_pin: int):
    """Map a Teensy socket (part, pin) to a GPIO int or a rail name."""
    table = TEENSY_PARTS[part]
    if not (1 <= socket_pin <= 24):
        raise ValueError(f"{part} socket pin {socket_pin} out of range 1..24")
    return table[socket_pin]


def net_to_tokens(csv_path: str) -> dict:
    """Return {net: sorted list of Teensy tokens} for every net.

    A token is a GPIO int or a rail name ('GND'/'3V3'/'VIN'). Only the Teensy
    socket rows contribute tokens; all other parts are ignored.
    """
    nets: dict[str, set] = {}
    with open(csv_path, newline="") as fh:
        reader = csv.DictReader(fh)
        required = {"net", "ref", "part", "pin"}
        if reader.fieldnames is None or not required.issubset(reader.fieldnames):
            raise ValueError(
                f"{csv_path}: expected columns net,ref,part,pin; got {reader.fieldnames}"
            )
        for row in reader:
            part = (row["part"] or "").strip()
            if part not in TEENSY_PARTS:
                continue
            net = (row["net"] or "").strip()
            socket_pin = int((row["pin"] or "").strip())
            token = _socket_token(part, socket_pin)
            nets.setdefault(net, set()).add(token)
    return {net: sorted(toks, key=_sort_key) for net, toks in nets.items()}


def _sort_key(tok):
    return (0, tok) if isinstance(tok, int) else (1, str(tok))


def signal_nets(csv_path: str) -> dict:
    """Return {net: gpio_int} for nets that land on exactly one GPIO pin.

    Rail-only nets (GND/3V3/VIN) are excluded. A signal net that resolves to
    more than one distinct GPIO, or mixes a GPIO with a rail, is a wiring error
    and is raised rather than returned.
    """
    out: dict[str, int] = {}
    for net, toks in net_to_tokens(csv_path).items():
        gpios = [t for t in toks if isinstance(t, int)]
        rails = [t for t in toks if not isinstance(t, int)]
        if not gpios:
            continue  # pure power/ground net
        if len(set(gpios)) > 1:
            raise ValueError(f"net {net!r} lands on multiple GPIOs {gpios}")
        if rails:
            raise ValueError(f"net {net!r} mixes GPIO {gpios} with rail(s) {rails}")
        out[net] = gpios[0]
    return out


def _print_table(csv_path: str) -> None:
    tokens = net_to_tokens(csv_path)
    signals = signal_nets(csv_path)
    print(f"# {csv_path}")
    print(f"{'net':<14} teensy_pin")
    print("-" * 26)
    for net in sorted(signals, key=lambda n: signals[n]):
        print(f"{net:<14} {signals[net]}")
    rails = {net: toks for net, toks in tokens.items()
             if all(not isinstance(t, int) for t in toks)}
    if rails:
        print()
        print("# power / ground nets (not signal pins)")
        for net in sorted(rails):
            print(f"{net:<14} {', '.join(str(t) for t in rails[net])}")


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        print(f"usage: {argv[0]} <connections.csv>", file=sys.stderr)
        return 2
    _print_table(argv[1])
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
