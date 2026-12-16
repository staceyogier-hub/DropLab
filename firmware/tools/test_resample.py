#!/usr/bin/env python3
"""Test adr2csv's measured-rate reporting and uniform resampling (motion roles).

A force MOTION node (CANOPY/EXTRACT) reads its sensors on the ADS1220 DRDY edge,
so its row cadence is the converter's own rate (nominally 2000 SPS +/- oscillator
tolerance), not the header nominal. `adr2csv --resample` maps those true-timestamp
rows onto a uniform grid for the downstream filters and reports the MEASURED rate.

This builds a motion log 2% fast and one 2% slow and checks both convert to
gap-free rows with correct timestamps, adr2csv reports the true (measured) rate,
and the resampled grid is uniform at that rate with endpoints preserved.

(Rev B TENSION no longer uses this path: it logs per-channel LoadSample records
and ALWAYS resamples onto one grid — exercised by tools/test_end_to_end.py's skew
test. This test keeps coverage of the motion `--resample` path.)

Standard library only; run directly (exit 0 = pass).
"""
import contextlib
import csv
import io
import os
import re
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adr2csv  # noqa: E402

NOMINAL_HZ = 2000
ROLE_CANOPY = 2
A = (1.0, 2.0)    # per-channel ramp intercepts
B = (10.0, -5.0)  # per-channel ramp slopes (per second)
START_US = 1_000_000_000
# Motion channel names that map to CSV columns (adr2csv.MOTION_NAME_TO_COLUMN).
NAMES = (b"ax_g", b"ay_g")


def build_motion_log(rate_true_hz, n):
    """A valid ADR v1 MOTION (CANOPY) log: n Sample records at rate_true_hz, 2
    channels, each a linear ramp in time so linear resampling is exact."""
    cc = 2
    h = bytearray(adr2csv.HEADER_SIZE)
    h[0:4] = adr2csv.FILE_MAGIC
    struct.pack_into("<H", h, 4, 1)              # format_version
    struct.pack_into("<H", h, 6, adr2csv.HEADER_SIZE)
    struct.pack_into("<I", h, 8, 0x010100)       # firmware_version
    struct.pack_into("<H", h, 12, ROLE_CANOPY)
    struct.pack_into("<H", h, 14, cc)
    struct.pack_into("<I", h, 16, NOMINAL_HZ)    # header NOMINAL rate
    h[20] = 2                                    # time_source gnss
    h[21] = 0                                    # calibration_in_use (motion: n/a)
    struct.pack_into("<H", h, 22, 12 + 4 * cc)   # sample_record_size (motion)
    struct.pack_into("<H", h, 24, adr2csv.TRIGGER_RECORD_SIZE)
    struct.pack_into("<q", h, 32, START_US)
    struct.pack_into("<q", h, 40, 10)
    h[48:48 + 8] = b"CANOPY-1"
    for c, nm in enumerate(NAMES):
        off = 80 + c * adr2csv.NAME_LEN
        h[off:off + len(nm)] = nm
    struct.pack_into("<I", h, adr2csv.HEADER_SIZE - 4,
                     zlib.crc32(bytes(h[:adr2csv.HEADER_SIZE - 4])) & 0xFFFFFFFF)

    area = bytearray()
    ts = []
    for i in range(n):
        t = START_US + round(i * 1_000_000.0 / rate_true_hz)
        ts.append(t)
        rel = (t - START_US) / 1_000_000.0
        v0 = A[0] + B[0] * rel
        v1 = A[1] + B[1] * rel
        area += struct.pack("<BBHqff", adr2csv.REC_SAMPLE, 0x03, i & 0xFFFF, t,
                            v0, v1)

    f = bytearray(adr2csv.FOOTER_SIZE)
    f[0:4] = adr2csv.FOOTER_MAGIC
    struct.pack_into("<H", f, 4, adr2csv.FOOTER_SIZE)
    struct.pack_into("<Q", f, 8, n)
    struct.pack_into("<Q", f, 16, 0)   # overruns
    struct.pack_into("<Q", f, 24, 0)   # triggers
    struct.pack_into("<q", f, 32, ts[-1])
    struct.pack_into("<I", f, 40, zlib.crc32(bytes(area)) & 0xFFFFFFFF)
    struct.pack_into("<I", f, 44, zlib.crc32(bytes(f[:44])) & 0xFFFFFFFF)
    return bytes(h) + bytes(area) + bytes(f)


def run_convert(data, resample):
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as tf:
        tf.write(data)
        path = tf.name
    out, err = io.StringIO(), io.StringIO()
    try:
        with contextlib.redirect_stderr(err):
            rc = adr2csv.convert(path, out, allow_gaps=False,
                                 resample_uniform=resample)
    finally:
        os.unlink(path)
    return rc, out.getvalue(), err.getvalue()


def parse_measured(stderr):
    m = re.search(r"measured row rate:\s*([0-9.]+)\s*Hz", stderr)
    assert m, "no measured-rate line in:\n" + stderr
    return float(m.group(1))


def times_from_csv(csv_text):
    rows = list(csv.DictReader(io.StringIO(csv_text)))
    # A motion node emits one row per sample time.
    times = [float(r["t_s"]) for r in rows]
    return rows, times


def check_rate(rate_true_hz, label):
    n = 4000
    data = build_motion_log(rate_true_hz, n)

    # Plain convert: no gaps flagged (+-2% is within tolerance), rate reported.
    rc, _out, err = run_convert(data, resample=False)
    assert rc == 0, "%s: plain convert rc=%d\n%s" % (label, rc, err)
    mrate = parse_measured(err)
    rel = abs(mrate - rate_true_hz) / rate_true_hz
    assert rel < 0.005, "%s: measured %.3f vs true %d (%.3f%%)" % (
        label, mrate, rate_true_hz, 100 * rel)

    # Resample: uniform, gap-free, endpoints preserved, values interpolated right.
    rc, out, err = run_convert(data, resample=True)
    assert rc == 0, "%s: resample rc=%d\n%s" % (label, rc, err)
    assert "resampled to a uniform" in err, err
    rows, times = times_from_csv(out)
    assert len(times) >= n - 1, "%s: too few grid rows (%d)" % (label, len(times))
    # Gap-free: consecutive grid dt is constant to the microsecond resolution.
    dts = [round((times[i] - times[i - 1]) * 1e6) for i in range(1, len(times))]
    assert max(dts) - min(dts) <= 1, "%s: grid not uniform, dt spread %r" % (
        label, (min(dts), max(dts)))
    grid_hz = 1.0 / (sum(dts) / len(dts) / 1e6)
    assert abs(grid_hz - rate_true_hz) / rate_true_hz < 0.005, \
        "%s: grid rate %.3f vs true %d" % (label, grid_hz, rate_true_hz)
    # Endpoints preserved.
    assert abs(times[0] - START_US / 1e6) < 1e-6, "%s: first t %.6f" % (label,
                                                                        times[0])
    # Interpolated values match the linear ramp at a mid grid point (ax_g column).
    mid = rows[len(times) // 2]
    rel_s = float(mid["t_s"]) - START_US / 1e6
    expect0 = A[0] + B[0] * rel_s
    assert abs(float(mid["ax_g"]) - expect0) < 1e-2, \
        "%s: ax_g %.4f vs expected %.4f" % (label, float(mid["ax_g"]), expect0)
    print("PASS %s: measured %.2f Hz, uniform grid %.2f Hz, %d grid rows" % (
        label, mrate, grid_hz, len(times)))


def main():
    check_rate(round(NOMINAL_HZ * 1.02), "2% fast")   # 2040 Hz
    check_rate(round(NOMINAL_HZ * 0.98), "2% slow")   # 1960 Hz
    print("All resample tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
