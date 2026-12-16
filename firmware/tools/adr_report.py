#!/usr/bin/env python3
"""adr_report — bench-quality report for an ADIS ADR binary log (v1).

Reads a capture written by the firmware (the same format as docs/log-format.md
and tools/adr2csv.py) and prints the acceptance numbers for a bench run:

  * sample-record count against the expected count (from the capture window and
    the header's nominal rate, or an explicit --duration);
  * the ring-buffer overrun count (from the footer, authoritative — Rule 4);
  * the largest gap in the sample timestamps (and how many samples it implies
    were missed);
  * the distribution of SD write latency as a histogram, from the write-latency
    diagnostic records the firmware logs once per flush (type 4; see
    docs/log-format.md). Sample timestamps cannot show write latency — samples
    are timestamped at acquisition in the ISR — so the firmware measures the SD
    write-burst time and logs the per-interval worst case.

The run PASSES when there are no overruns and no timestamp gaps. This does not
make any airworthiness determination; it reports what the capture shows.

Shares the parser with adr2csv.py so the two never drift. Standard library only
(Python 3.8+). Reads the binary; it does not need the CSV.

Usage:
  adr_report.py CAPTURE.bin [--duration SECONDS] [--expect-samples N]
  adr_report.py --selftest
"""

import argparse
import os
import struct
import sys
import zlib

# Share the one parser with the converter (same directory). Python puts the
# script's own directory on sys.path[0], so this imports tools/adr2csv.py.
import adr2csv

# Histogram bucket upper edges for SD write latency, microseconds. At 2000 Hz
# the sample period is 500 us; a write burst longer than the ring depth risks an
# overrun, so the buckets straddle that region.
_LAT_EDGES_US = [100, 250, 500, 1000, 2000, 5000, 10000]


def _fmt_us(us):
    """Human microseconds: us / 'x.y ms' / 'x.y s'."""
    us = int(us)
    if us < 1000:
        return "%d us" % us
    if us < 1_000_000:
        return "%.2f ms" % (us / 1000.0)
    return "%.3f s" % (us / 1_000_000.0)


def _bucket_labels():
    labels = []
    lo = 0
    for e in _LAT_EDGES_US:
        labels.append("%s-%s" % (_fmt_us(lo), _fmt_us(e)))
        lo = e
    labels.append(">= %s" % _fmt_us(_LAT_EDGES_US[-1]))
    return labels


def latency_histogram(latencies):
    """Bucket the per-interval worst write-burst times. Returns (counts, labels)."""
    counts = [0] * (len(_LAT_EDGES_US) + 1)
    for _t_us, max_write_us, _n in latencies:
        placed = False
        for i, e in enumerate(_LAT_EDGES_US):
            if max_write_us < e:
                counts[i] += 1
                placed = True
                break
        if not placed:
            counts[-1] += 1
    return counts, _bucket_labels()


def _percentile(sorted_vals, q):
    """Nearest-rank percentile (q in [0,100]); sorted_vals must be sorted."""
    if not sorted_vals:
        return None
    k = max(1, int(round(q / 100.0 * len(sorted_vals)))) - 1
    k = min(k, len(sorted_vals) - 1)
    return sorted_vals[k]


def largest_gap(samples, rate_hz):
    """Return (max_dt_us, index, missed) for the biggest forward step, or None."""
    if len(samples) < 2:
        return None
    nominal = 1_000_000.0 / rate_hz if rate_hz > 0 else 0.0
    worst_dt = -1
    worst_i = 0
    for i in range(1, len(samples)):
        dt = samples[i][0] - samples[i - 1][0]
        if dt > worst_dt:
            worst_dt = dt
            worst_i = i
    missed = 0
    if nominal > 0 and worst_dt > 1.5 * nominal:
        missed = int(round(worst_dt / nominal)) - 1
    return worst_dt, worst_i, missed


def report(path, out, duration=None, expect_samples=None):
    with open(path, "rb") as fh:
        buf = fh.read()

    header = adr2csv.parse_header(buf)   # fatal (FormatError) on a bad header
    footer = adr2csv.parse_footer(buf)
    if footer is not None:
        area = buf[adr2csv.HEADER_SIZE:len(buf) - adr2csv.FOOTER_SIZE]
    else:
        area = buf[adr2csv.HEADER_SIZE:]

    samples, triggers, timestates, latencies, loadsamples, truncated = \
        adr2csv.walk_records(area, header)

    rate = header["row_rate_hz"]
    channels = header["channel_count"]
    is_tension = header["role"] == adr2csv.ROLE_TENSION
    if is_tension:
        # Rev B: a TENSION node logs one LoadSample record PER CHANNEL per frame
        # (the five ADS1220s run on independent oscillators). Use channel 0 as the
        # reference frame stream for the record count and timestamp-gap analysis
        # (adr2csv judges gaps on channel 0 too); each frame contributes `channels`
        # records, so the CSV has channels x frames rows.
        samples = [(t_us, seq, 0, (kN,))
                   for (t_us, seq, ch, kN) in loadsamples if ch == 0]
    n = len(samples)
    csv_rows = n * channels if is_tension else n

    w = out.write
    w("=" * 68 + "\n")
    w("ADIS ADR bench report: %s\n" % os.path.basename(path))
    w("=" * 68 + "\n")
    w("node=%s role=%d rate=%d Hz channels=%d timebase=%s est_err=%d us\n" %
      (header["node_id"] or "?", header["role"], rate, channels,
       adr2csv.STATE_NAMES.get(header["time_source"], str(header["time_source"])),
       header["est_time_error_us"]))
    if header["calibration_in_use"]:
        w("calibration: in use (%s)\n" % (header["calibration_id"] or "?"))
    else:
        w("calibration: NOT in use (raw counts)\n")

    # --- capture window ---
    span_us = (samples[-1][0] - samples[0][0]) if n >= 2 else 0
    if footer is not None:
        wall_us = footer["end_utc_us"] - header["start_utc_us"]
    else:
        wall_us = span_us
    w("\n-- capture window --\n")
    w("  sample records      : %d\n" % n)
    if is_tension:
        w("  CSV rows (x%d chan) : %d\n" % (channels, csv_rows))
    w("  first->last sample  : %s\n" % _fmt_us(span_us))
    w("  start->finish       : %s%s\n" %
      (_fmt_us(wall_us), "" if footer is not None else " (no footer; from samples)"))

    # --- expected vs actual ---
    problems = []
    if expect_samples is not None:
        expected = int(expect_samples)
        basis = "requested (--expect-samples)"
    elif duration is not None:
        expected = int(round(rate * float(duration)))
        basis = "%.3f s requested x %d Hz" % (float(duration), rate)
    else:
        # Expected over the window actually recorded.
        expected = int(round(rate * (wall_us / 1_000_000.0))) if rate > 0 else n
        basis = "%s window x %d Hz" % (_fmt_us(wall_us), rate)
    short = expected - n
    w("\n-- row count vs expected --\n")
    w("  expected sample recs : %d  (%s)\n" % (expected, basis))
    w("  actual sample recs   : %d\n" % n)
    if expected > 0:
        w("  shortfall            : %d  (%.3f%%)\n" %
          (short, 100.0 * short / expected))
    if short > 0:
        # A shortfall beyond one sample of rounding is missing data.
        if short > 1:
            problems.append("%d fewer samples than expected" % short)

    # --- overruns (Rule 4, authoritative) ---
    w("\n-- overruns (ring buffer, Rule 4) --\n")
    if footer is not None:
        ov = footer["overrun_count"]
        w("  dropped samples      : %d\n" % ov)
        if ov:
            problems.append("%d sample(s) dropped (ring overrun)" % ov)
    else:
        w("  dropped samples      : unknown (no footer — power loss / truncation)\n")
        problems.append("no footer: overrun count and CRC not verifiable")
    if truncated:
        w("  truncated tail       : %d trailing byte(s) (partial record)\n" % truncated)

    # --- largest timestamp gap ---
    w("\n-- largest timestamp gap --\n")
    g = largest_gap(samples, rate)
    if g is None:
        w("  (fewer than 2 samples)\n")
    else:
        dt_us, idx, missed = g
        nominal_us = (1_000_000.0 / rate) if rate > 0 else 0.0
        w("  largest step         : %s (nominal %s) before sample %d\n" %
          (_fmt_us(dt_us), _fmt_us(nominal_us) if nominal_us else "?", idx))
        if missed > 0:
            w("  implied missed       : ~%d sample(s)\n" % missed)
            problems.append("timestamp gap of ~%d missed sample(s)" % missed)
        # Any backward/zero step is a time fault.
        nonmono = sum(1 for i in range(1, n) if samples[i][0] <= samples[i - 1][0])
        if nonmono:
            w("  non-monotonic steps  : %d\n" % nonmono)
            problems.append("%d non-monotonic timestamp(s)" % nonmono)

    # --- SD write latency histogram ---
    w("\n-- SD write latency (per-flush worst burst) --\n")
    if not latencies:
        w("  no write-latency records in this capture.\n")
        w("  (older firmware, or a build that does not log type-4 records.)\n")
    else:
        maxima = sorted(l[1] for l in latencies)
        counts, labels = latency_histogram(latencies)
        total = len(latencies)
        peak = max(maxima)
        w("  records              : %d (one per flush interval)\n" % total)
        w("  worst burst          : %s\n" % _fmt_us(peak))
        w("  p50 / p95 of worst   : %s / %s\n" %
          (_fmt_us(_percentile(maxima, 50)), _fmt_us(_percentile(maxima, 95))))
        width = max(counts) or 1
        w("  histogram:\n")
        for lab, c in zip(labels, counts):
            bar = "#" * int(round(40.0 * c / width)) if c else ""
            w("    %-18s %5d  %s\n" % (lab, c, bar))
        # At the nominal rate, a burst longer than ~0.25 s of ring is the danger
        # zone; flag it so the operator fixes the writer, not the rate.
        if rate > 0:
            ring_budget_us = 0.25 * 1_000_000.0  # kRingSeconds default
            near = sum(1 for m in maxima if m >= 0.5 * ring_budget_us)
            if near:
                w("  NOTE: %d interval(s) within 2x of the ring's write-latency "
                  "budget (%s).\n" % (near, _fmt_us(ring_budget_us)))

    # --- events ---
    if triggers or timestates:
        w("\n-- events --\n")
        for t_us, _seq, source, value in triggers:
            w("  trigger: %s @ %s value=%g\n" %
              (adr2csv.TRIGGER_SOURCE_NAMES.get(source, str(source)),
               adr2csv.fmt_time(t_us), value))
        for t_us, st, source, est in timestates:
            w("  time-state: %s via %s @ %s est_err=%d us\n" %
              (adr2csv.STATE_NAMES.get(st, str(st)),
               adr2csv.SOURCE_NAMES.get(source, str(source)),
               adr2csv.fmt_time(t_us), est))

    # --- verdict ---
    w("\n" + "=" * 68 + "\n")
    if problems:
        w("RESULT: PROBLEMS FOUND\n")
        for p in problems:
            w("  - %s\n" % p)
        w("If overruns appear, fix the SD writer/flush cadence, not the sample "
          "rate (Rule 3/4).\n")
    else:
        w("RESULT: clean — no overruns, no timestamp gaps over this capture.\n")
    w("=" * 68 + "\n")
    return 1 if problems else 0


# --------------------------------------------------------------------------
# Self-test: build a synthetic capture in memory, write it to a temp file, and
# check both this report and adr2csv's type-4 skip. No hardware, no fixtures.
# --------------------------------------------------------------------------
def _build_capture(rate_hz, n_samples, channels, role, drop_at=None,
                   latencies_us=None, with_footer=True):
    """Return bytes for a valid v1 capture with optional write-latency records."""
    def crc(b):
        return zlib.crc32(b) & 0xFFFFFFFF

    # Header (512).
    h = bytearray(512)
    h[0:4] = b"ADR1"
    struct.pack_into("<H", h, 4, 1)              # format_version
    struct.pack_into("<H", h, 6, 512)            # header_size
    struct.pack_into("<I", h, 8, (1 << 16))      # firmware_version
    struct.pack_into("<H", h, 12, role)          # role
    struct.pack_into("<H", h, 14, channels)      # channel_count
    struct.pack_into("<I", h, 16, rate_hz)       # row_rate_hz
    h[20] = 2                                     # time_source = gnss
    h[21] = 0                                     # flags
    tension = (role == adr2csv.ROLE_TENSION)
    rec_size = 16 if tension else 12 + 4 * channels  # LoadSample(16) vs Sample
    struct.pack_into("<H", h, 22, rec_size)      # sample_record_size
    struct.pack_into("<H", h, 24, 16)            # trigger_record_size
    start_us = 1_000_000_000
    struct.pack_into("<q", h, 32, start_us)
    struct.pack_into("<q", h, 40, 8)             # est_time_error_us
    h[48:48 + 4] = b"TEST"
    for c in range(channels):
        name = ("ch%d" % c).encode()
        h[80 + c * 16:80 + c * 16 + len(name)] = name
    struct.pack_into("<I", h, 508, crc(bytes(h[:508])))

    period = 1_000_000 // rate_hz
    area = bytearray()
    # One time-state record up front.
    ts = bytearray(24)
    ts[0] = 3
    ts[1] = 2
    ts[2] = 3
    struct.pack_into("<q", ts, 4, start_us)
    struct.pack_into("<q", ts, 12, 8)
    area += ts

    last_t = start_us
    for i in range(n_samples):
        t = start_us + i * period
        if drop_at is not None and i >= drop_at:
            t += period  # a one-sample hole from drop_at onward
        if tension:
            # One LoadSample record per channel, all sharing this frame's t.
            for c in range(channels):
                rec = bytearray(16)
                rec[0] = 5                       # REC_LOADSAMPLE
                rec[1] = c                       # channel
                struct.pack_into("<H", rec, 2, i & 0xFFFF)
                struct.pack_into("<q", rec, 4, t)
                struct.pack_into("<f", rec, 12, float(c) + 0.5)
                area += rec
        else:
            rec = bytearray(12 + 4 * channels)
            rec[0] = 1
            rec[1] = 0
            struct.pack_into("<H", rec, 2, i & 0xFFFF)
            struct.pack_into("<q", rec, 4, t)
            for c in range(channels):
                struct.pack_into("<f", rec, 12 + c * 4, float(c) + 0.5)
            area += rec
        last_t = t
        # Interleave a write-latency record roughly every rate samples.
        if latencies_us and (i % rate_hz) == (rate_hz - 1):
            k = (i // rate_hz) % len(latencies_us)
            lr = bytearray(16)
            lr[0] = 4
            struct.pack_into("<H", lr, 2, rate_hz)
            struct.pack_into("<q", lr, 4, t)
            struct.pack_into("<I", lr, 12, int(latencies_us[k]))
            area += lr

    buf = bytes(h) + bytes(area)
    if with_footer:
        f = bytearray(48)
        f[0:4] = b"ADRF"
        struct.pack_into("<H", f, 4, 48)
        # The writer counts each record as a sample, so a TENSION capture's footer
        # count is frames x channels (one LoadSample per channel per frame).
        struct.pack_into("<Q", f, 8, n_samples * channels if tension else n_samples)
        struct.pack_into("<Q", f, 16, 0)          # overrun_count
        struct.pack_into("<Q", f, 24, 0)          # trigger_count
        struct.pack_into("<q", f, 32, last_t)
        struct.pack_into("<I", f, 40, crc(bytes(area)))
        struct.pack_into("<I", f, 44, crc(bytes(f[:44])))
        buf += bytes(f)
    return buf


def _selftest():
    import io
    import tempfile

    rate, n, ch = 2000, 4000, 5         # 2 s at 2000 Hz, 5 tension channels
    lat = [80, 300, 700, 1500]          # µs, spread across the buckets
    data = _build_capture(rate, n, ch, adr2csv.ROLE_TENSION, latencies_us=lat)

    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "selftest.bin")
        with open(path, "wb") as fh:
            fh.write(data)

        # 1) report parses it and reports a clean, consistent capture.
        sink = io.StringIO()
        rc = report(path, sink, duration=2.0)
        text = sink.getvalue()
        assert rc == 0, "clean capture should pass:\n" + text
        assert "actual sample recs   : 4000" in text, text
        assert "expected sample recs : 4000" in text, text
        assert "RESULT: clean" in text, text
        # Histogram placed the four latencies in four distinct buckets.
        hist, _labels = latency_histogram(
            [(0, u, 0) for u in lat])
        assert hist[0] == 1 and hist[2] == 1 and hist[3] == 1 and hist[4] == 1, hist

        # 2) adr2csv skips type-4 records and still converts cleanly.
        csv_sink = io.StringIO()
        crc_rc = adr2csv.convert(path, csv_sink, allow_gaps=False)
        assert crc_rc == 0, "adr2csv should accept the capture (rc=%d)" % crc_rc
        # One CSV header + one row per channel per sample.
        rows = [r for r in csv_sink.getvalue().splitlines() if r]
        assert len(rows) == 1 + n * ch, "csv rows=%d" % len(rows)

        # 3) a one-sample hole is reported as a gap (non-zero exit).
        gap = _build_capture(rate, n, ch, adr2csv.ROLE_TENSION,
                             drop_at=1000, latencies_us=lat)
        gpath = os.path.join(d, "gap.bin")
        with open(gpath, "wb") as fh:
            fh.write(gap)
        gsink = io.StringIO()
        grc = report(gpath, gsink, duration=2.0)
        gtext = gsink.getvalue()
        assert grc == 1, "gap capture should fail:\n" + gtext
        assert "missed" in gtext, gtext

    sys.stderr.write("adr_report self-test: PASSED\n")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Bench-quality report for an ADIS ADR binary log (v1).")
    ap.add_argument("input", nargs="?", help="path to the binary .bin capture")
    ap.add_argument("--duration", type=float,
                    help="requested capture length in seconds (sets the expected "
                         "sample count = duration x rate)")
    ap.add_argument("--expect-samples", type=int,
                    help="expected sample-record count (overrides --duration)")
    ap.add_argument("--selftest", action="store_true",
                    help="run the built-in self-test (no file needed)")
    args = ap.parse_args(argv)

    if args.selftest:
        return _selftest()
    if not args.input:
        ap.error("an input capture is required (or use --selftest)")
    try:
        return report(args.input, sys.stdout, duration=args.duration,
                      expect_samples=args.expect_samples)
    except adr2csv.FormatError as e:
        sys.stderr.write("FATAL: %s\n" % e)
        return 1
    except FileNotFoundError:
        sys.stderr.write("FATAL: no such file: %s\n" % args.input)
        return 1


if __name__ == "__main__":
    sys.exit(main())
