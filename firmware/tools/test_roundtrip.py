#!/usr/bin/env python3
"""Integration test: firmware log -> adr2csv round-trip.

Builds tools/make_capture.cpp against the real firmware log code
(src/core/log_format.cpp + src/core/log_writer.cpp), runs it to produce a binary
capture plus a sidecar of the exact expected values, then checks that:

  1. a file written by the firmware code round-trips through adr2csv.py
     bit-exact for values and exact to the microsecond for time (Rev B: the
     per-channel LoadSample records are logged aligned, so adr2csv's one-grid
     resample is an identity and the values survive unchanged);
  2. a file truncated before the footer is still readable (power-loss safety);
  3. a corrupted byte is detected (record-area CRC), and is fatal;
  4. a timestamp gap is reported and is fatal unless --allow-gaps is given;
  5. a pre-allocated tail left after a power loss (records then unwritten padding,
     no footer) is recovered: the intact records are salvaged, the padding is
     stopped at and reported (open question #10 / tail recovery).

Standard library only. Run from anywhere:  python3 tools/test_roundtrip.py
"""

import csv
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # firmware/
ADR2CSV = os.path.join(ROOT, "tools", "adr2csv.py")
GEN_SRC = os.path.join(ROOT, "tools", "make_capture.cpp")

HEADER_SIZE = 512
FOOTER_SIZE = 48
TIMESTATE_SIZE = 24               # one leading time-state record (Rule 6)
CHANNELS = 5                      # 5-channel TENSION capture
LOADSAMPLE_SIZE = 16              # Rev B: one LoadSample record per channel/frame
REC_START = HEADER_SIZE + TIMESTATE_SIZE  # first LoadSample record offset
CHANNEL_NAMES = ["SLING-L1", "SLING-L2", "SLING-L3", "SLING-L4", "SLING-APEX"]

_fails = 0


def check(cond, msg):
    global _fails
    if cond:
        print("  ok: " + msg)
    else:
        _fails += 1
        print("  FAIL: " + msg)


def run_adr2csv(bin_path, csv_path, allow_gaps=False):
    cmd = [sys.executable, ADR2CSV, bin_path, "-o", csv_path]
    if allow_gaps:
        cmd.append("--allow-gaps")
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stderr


def parse_t_us(s):
    sign = -1 if s.startswith("-") else 1
    s = s.lstrip("-")
    whole, _, frac = s.partition(".")
    frac = (frac + "000000")[:6]
    return sign * (int(whole) * 1_000_000 + int(frac))


def load_expected(path):
    with open(path, "rb") as f:
        data = f.read()
    channels, samples = struct.unpack_from("<II", data, 0)
    off = 8
    rows = []
    for _ in range(samples):
        t_us = struct.unpack_from("<q", data, off)[0]
        off += 8
        vals = list(struct.unpack_from("<%df" % channels, data, off))
        off += 4 * channels
        rows.append((t_us, vals))
    return channels, rows


def build_generator(workdir):
    exe = os.path.join(workdir, "make_capture")
    cmd = ["g++", "-std=gnu++17", "-O2", "-Wall", "-Wextra",
           "-I", os.path.join(ROOT, "include"),
           os.path.join(ROOT, "src", "core", "log_format.cpp"),
           os.path.join(ROOT, "src", "core", "log_writer.cpp"),
           GEN_SRC, "-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stderr)
        raise SystemExit("failed to build make_capture")
    return exe


def main():
    workdir = tempfile.mkdtemp(prefix="adr_roundtrip_")
    bin_path = os.path.join(workdir, "capture.bin")
    exp_path = os.path.join(workdir, "capture.expected")
    csv_path = os.path.join(workdir, "out.csv")

    print("building generator (against the real firmware log code)...")
    exe = build_generator(workdir)
    r = subprocess.run([exe, bin_path, exp_path], capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stderr)
        raise SystemExit("make_capture failed")
    print("  " + r.stderr.strip())

    channels, expected = load_expected(exp_path)

    # --- 1. clean round-trip, bit-exact values + exact microsecond time -------
    print("\n[1] clean capture round-trips bit-exact")
    rc, err = run_adr2csv(bin_path, csv_path)
    check(rc == 0, "adr2csv exits 0 on a clean file")
    with open(csv_path, newline="") as f:
        rows = list(csv.DictReader(f))
    check(len(rows) == len(expected) * channels,
          "row count = samples*channels (%d)" % (len(expected) * channels))

    mism_val = 0
    mism_t = 0
    mism_node = 0
    for k, row in enumerate(rows):
        i, c = divmod(k, channels)
        exp_t, exp_vals = expected[i]
        if parse_t_us(row["t_s"]) != exp_t:
            mism_t += 1
        if float(row["tension_kN"]) != exp_vals[c]:
            mism_val += 1
        if row["node_id"] != CHANNEL_NAMES[c]:
            mism_node += 1
    check(mism_t == 0, "every t_s exact to the microsecond")
    check(mism_val == 0, "every tension_kN bit-exact to the stored float32")
    check(mism_node == 0, "each channel row carries its own node_id (Rule 5)")
    # non-tension columns are blank for a TENSION capture
    check(all(rows[0][c] == "" for c in
              ["ax_g", "ay_g", "az_g", "roll_deg", "pitch_deg", "yaw_deg",
               "alt_m", "vz_mps"]),
          "motion columns blank for a tension node")

    # --- 2. truncated (no footer) is still readable ---------------------------
    print("\n[2] file truncated before the footer is still readable")
    with open(bin_path, "rb") as f:
        full = f.read()
    trunc_path = os.path.join(workdir, "trunc.bin")
    with open(trunc_path, "wb") as f:
        f.write(full[:-FOOTER_SIZE])            # drop the footer
    tcsv = os.path.join(workdir, "trunc.csv")
    rc, err = run_adr2csv(trunc_path, tcsv)
    check(rc == 0, "adr2csv exits 0 without a footer")
    check("no valid footer" in err, "warns that the footer is missing")
    with open(tcsv, newline="") as f:
        trows = list(csv.DictReader(f))
    check(len(trows) == len(expected) * channels,
          "all intact sample records still converted")

    # also tolerate a partial trailing record (mid-record truncation)
    partial_path = os.path.join(workdir, "partial.bin")
    with open(partial_path, "wb") as f:
        f.write(full[:-FOOTER_SIZE - 10])       # footer + 10 bytes of last sample
    rc, err = run_adr2csv(partial_path, os.path.join(workdir, "partial.csv"))
    check(rc == 0, "adr2csv exits 0 with a partial trailing record")
    check("truncated" in err, "warns about the partial trailing record")

    # --- 3. a corrupted byte is detected (record-area CRC) --------------------
    print("\n[3] a corrupted byte is detected")
    corrupt = bytearray(full)
    corrupt[REC_START + 13] ^= 0x01             # flip a bit in the first sample
    corrupt_path = os.path.join(workdir, "corrupt.bin")
    with open(corrupt_path, "wb") as f:
        f.write(corrupt)
    rc, err = run_adr2csv(corrupt_path, os.path.join(workdir, "corrupt.csv"))
    check(rc != 0, "adr2csv exits non-zero on a corrupted file")
    check("CRC" in err, "reports a CRC mismatch")
    # CRC stays fatal even with --allow-gaps
    rc2, _ = run_adr2csv(corrupt_path, os.path.join(workdir, "corrupt2.csv"),
                         allow_gaps=True)
    check(rc2 != 0, "CRC failure is fatal even with --allow-gaps")

    # --- 4. a timestamp gap is reported and gated by --allow-gaps -------------
    print("\n[4] a timestamp gap is reported (and --allow-gaps accepts it)")
    # Start from the footer-less file (so CRC does not pre-empt gap detection)
    # and drop CHANNEL 0 of an early frame to open a 2x spacing gap. adr2csv judges
    # gaps on the reference channel (channel 0), so the deleted record must be a
    # channel-0 record: records are frame-major, so frame 10 channel 0 is index
    # 10*CHANNELS + 0.
    nofoot = bytearray(full[:-FOOTER_SIZE])
    cut = REC_START + (10 * CHANNELS + 0) * LOADSAMPLE_SIZE  # frame 10, channel 0
    del nofoot[cut:cut + LOADSAMPLE_SIZE]
    gap_path = os.path.join(workdir, "gap.bin")
    with open(gap_path, "wb") as f:
        f.write(nofoot)
    rc, err = run_adr2csv(gap_path, os.path.join(workdir, "gap.csv"))
    check(rc != 0, "adr2csv exits non-zero when a gap is found")
    check("gap" in err.lower(), "reports the timestamp gap")
    rc2, _ = run_adr2csv(gap_path, os.path.join(workdir, "gap2.csv"),
                         allow_gaps=True)
    check(rc2 == 0, "--allow-gaps downgrades the gap to a warning")

    # --- 5. pre-allocated tail after a power loss is recovered ----------------
    # On real hardware the file is pre-allocated (preAllocate), so a power loss
    # before finish()/truncate() leaves: records, then the unwritten extent
    # (zeros on a freshly formatted card). The converter must salvage the intact
    # records and stop at the padding, not read it as bogus records.
    print("\n[5] pre-allocated tail (power loss) is recovered")
    pad = b"\x00" * 600                          # unwritten pre-allocated extent
    padloss_path = os.path.join(workdir, "padloss.bin")
    with open(padloss_path, "wb") as f:
        f.write(full[:-FOOTER_SIZE] + pad)       # no footer, then zero padding
    pcsv = os.path.join(workdir, "padloss.csv")
    rc, err = run_adr2csv(padloss_path, pcsv)
    check(rc == 0, "adr2csv exits 0 on a padded power-loss file")
    check("no valid footer" in err, "warns that the footer is missing")
    check("pre-allocated tail" in err or "salvaged" in err,
          "reports the padding was stopped at and records salvaged")
    with open(pcsv, newline="") as f:
        prows = list(csv.DictReader(f))
    check(len(prows) == len(expected) * channels,
          "all intact sample records salvaged, padding not read as records")

    # Graceful degradation: even if truncate() never ran (footer present, THEN
    # padding), the records before the footer are still salvaged.
    padfoot_path = os.path.join(workdir, "padfoot.bin")
    with open(padfoot_path, "wb") as f:
        f.write(full + pad)                      # footer in the middle, then padding
    fcsv = os.path.join(workdir, "padfoot.csv")
    rc, err = run_adr2csv(padfoot_path, fcsv)
    check(rc == 0, "adr2csv exits 0 when a footer is followed by padding")
    with open(fcsv, newline="") as f:
        frows = list(csv.DictReader(f))
    check(len(frows) == len(expected) * channels,
          "records salvaged up to the mid-file footer")

    print("\n%s" % ("ALL ROUND-TRIP CHECKS PASSED" if _fails == 0
                    else "%d CHECK(S) FAILED" % _fails))
    return 1 if _fails else 0


if __name__ == "__main__":
    sys.exit(main())
