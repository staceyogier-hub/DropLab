# tools — host-side utilities

The node writes a compact binary log; these host tools read it. The on-SD format
is specified authoritatively in [`../docs/log-format.md`](../docs/log-format.md)
and mirrored by the firmware in `include/core/log_format.h`.

## `adr2csv.py` — binary log → DropLab CSV

Converts an ADR binary log (v1) to the exact DropLab CSV schema (Rule 5):

```
node_id, t_s, ax_g, ay_g, az_g, roll_deg, pitch_deg, yaw_deg, alt_m, vz_mps, tension_kN
```

```
python3 tools/adr2csv.py capture.bin -o capture.csv
python3 tools/adr2csv.py capture.bin            # CSV to stdout, report to stderr
python3 tools/adr2csv.py capture.bin --allow-gaps
```

Standard library only (Python 3.8+). It:

- reads and CRC-checks the 512-byte header (magic/version, node id, role, sample
  rate, channel list, timebase source + estimated error);
- walks the fixed-size records; for a **TENSION** node emits **one `node_id` per
  channel** (`SLING-L1`..`SLING-L4`, `SLING-APEX`), for motion nodes one row per
  sample mapping `ax_g/ay_g/az_g/alt_m` into columns (roll/pitch/yaw and vz are
  derived downstream and left blank — fusion stays off the node);
- verifies the record-area CRC-32 when a footer is present (a corrupted byte is
  **fatal**), and **copes with a missing footer** (power loss on impact) by
  converting the intact records and warning that integrity can't be checked;
- reports the recorded ring **overrun count** (Rule 4) and any **timestamp
  gaps**, and exits non-zero if either is found unless `--allow-gaps` is given
  (CRC and header errors stay fatal regardless).

## `make_capture.cpp` — synthetic capture generator

Writes a binary log using the **same firmware code** as the node
(`src/core/log_writer.cpp` + `src/core/log_format.cpp`), so tests and the demo
exercise the real on-SD format rather than a re-implementation. It also writes a
sidecar of the exact expected values for bit-exact comparison. Default output is
a 5 s, 2000 Hz, 5-channel TENSION capture with a manual trigger at t = 2.0 s.

```
g++ -std=gnu++17 -Iinclude src/core/log_format.cpp src/core/log_writer.cpp \
    tools/make_capture.cpp -o make_capture
./make_capture capture.bin capture.expected
```

Or via the Makefile: `make demo` (writes `demo/tension_demo.csv`).

## `test_roundtrip.py` — host integration test

Builds the generator, produces a capture, and checks the round-trip through
`adr2csv.py`: values bit-exact and time exact to the microsecond, a truncated
(footer-less) file still readable, a corrupted byte detected and fatal, and a
timestamp gap reported and gated by `--allow-gaps`.

```
python3 tools/test_roundtrip.py      # or: make roundtrip
```
