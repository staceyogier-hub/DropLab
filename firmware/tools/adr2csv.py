#!/usr/bin/env python3
"""adr2csv — convert an ADIS ADR binary log (v1) to the DropLab CSV schema.

Reads the binary format specified in docs/log-format.md (and mirrored by the
firmware in include/core/log_format.h), verifies the header and record-area
CRC-32, and writes:

    node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN

A TENSION node (role 4) emits one row per channel, labelled by the channel's
node_id (Rule 5). Motion nodes emit one row per sample and fill the columns the
DropLab schema names (ax_g/ay_g/az_g/alt_m); roll/pitch/yaw and vz are derived
downstream and left blank.

Integrity / quality (firmware Rule 4/7):
  * a bad header, an unparseable record, or a record-area CRC mismatch is FATAL;
  * ring-buffer overruns (from the footer) and timestamp gaps are reported, and
    the tool exits non-zero if either is found, UNLESS --allow-gaps is given
    (which downgrades both to warnings);
  * a missing footer (power loss / truncation) is tolerated: the intact records
    are still converted, with a warning that CRC and overruns can't be checked.

Standard library only (Python 3.8+).
"""

import argparse
import csv
import struct
import sys
import zlib

# --- format constants (keep in step with docs/log-format.md) -----------------
FILE_MAGIC = b"ADR1"
FOOTER_MAGIC = b"ADRF"
HEADER_SIZE = 512
FOOTER_SIZE = 48
MAX_CHANNELS = 12
NAME_LEN = 16

REC_SAMPLE = 1
REC_TRIGGER = 2
REC_TIMESTATE = 3
REC_WRITELATENCY = 4
REC_LOADSAMPLE = 5
TRIGGER_RECORD_SIZE = 16
TIMESTATE_RECORD_SIZE = 24
WRITELATENCY_RECORD_SIZE = 16
LOADSAMPLE_RECORD_SIZE = 16

ROLE_TENSION = 4
# header.time_source and time-state records carry the Timebase state.
STATE_NAMES = {0: "unlocked", 1: "beacon", 2: "gnss", 3: "holdover"}
SOURCE_NAMES = {0: "none", 1: "rtc", 2: "beacon", 3: "pps"}
TRIGGER_SOURCE_NAMES = {0: "none", 1: "g_threshold", 2: "kn_threshold",
                        3: "radio", 4: "manual"}

CSV_COLUMNS = ["node_id", "t_s", "ax_g", "ay_g", "az_g", "roll_deg",
               "pitch_deg", "yaw_deg", "alt_m", "vz_mps", "tension_kN"]

# Motion channel name -> DropLab CSV column (names not here are logged but have
# no column in the fixed schema; they feed host fusion, not the raw CSV).
MOTION_NAME_TO_COLUMN = {"ax_g": "ax_g", "ay_g": "ay_g", "az_g": "az_g",
                         "alt_m": "alt_m"}


class FormatError(Exception):
    """Fatal: the file is not a readable ADR v1 log."""


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def _name(raw):
    """Decode a fixed 16-byte name field (NUL-padded, non-UTF-8 tolerated)."""
    return raw.split(b"\x00", 1)[0].decode("ascii", "replace")


def fmt_time(t_us):
    """Exact seconds string from int64 microseconds (no float rounding)."""
    sign = "-" if t_us < 0 else ""
    a = abs(int(t_us))
    return "%s%d.%06d" % (sign, a // 1_000_000, a % 1_000_000)


def fmt_value(v):
    """Shortest decimal that round-trips the stored float32 value bit-exactly."""
    return repr(float(v))


def parse_header(buf):
    if len(buf) < HEADER_SIZE:
        raise FormatError("file shorter than a %d-byte header" % HEADER_SIZE)
    if buf[0:4] != FILE_MAGIC:
        raise FormatError("bad file magic %r (expected %r)" % (buf[0:4], FILE_MAGIC))
    h = {}
    h["format_version"] = struct.unpack_from("<H", buf, 4)[0]
    h["header_size"] = struct.unpack_from("<H", buf, 6)[0]
    h["firmware_version"] = struct.unpack_from("<I", buf, 8)[0]
    h["role"] = struct.unpack_from("<H", buf, 12)[0]
    h["channel_count"] = struct.unpack_from("<H", buf, 14)[0]
    h["row_rate_hz"] = struct.unpack_from("<I", buf, 16)[0]
    h["time_source"] = buf[20]
    h["calibration_in_use"] = bool(buf[21] & 0x01)
    h["sample_record_size"] = struct.unpack_from("<H", buf, 22)[0]
    h["trigger_record_size"] = struct.unpack_from("<H", buf, 24)[0]
    h["start_utc_us"] = struct.unpack_from("<q", buf, 32)[0]
    h["est_time_error_us"] = struct.unpack_from("<q", buf, 40)[0]
    h["node_id"] = _name(buf[48:64])
    h["calibration_id"] = _name(buf[64:80])
    names = []
    for c in range(MAX_CHANNELS):
        off = 80 + c * NAME_LEN
        names.append(_name(buf[off:off + NAME_LEN]))
    h["channel_names"] = names
    # Per-channel calibration provenance (Rule 8): zero counts at offset 272
    # (12 x int32) and scales kN/count at offset 320 (12 x float32). See
    # docs/log-format.md. These travel with the capture so a CSV carries the
    # exact numbers it was produced with, not an unverifiable flag.
    h["cal_zero"] = list(struct.unpack_from("<%di" % MAX_CHANNELS, buf, 272))
    h["cal_scale"] = list(struct.unpack_from("<%df" % MAX_CHANNELS, buf, 320))
    # Per-channel MEASURED rate (Hz) at offset 368 (Rev B: independent oscillators).
    h["channel_rate_hz"] = list(struct.unpack_from("<%df" % MAX_CHANNELS, buf, 368))

    if h["format_version"] != 1:
        raise FormatError("unsupported format_version %d" % h["format_version"])
    if h["channel_count"] > MAX_CHANNELS:
        raise FormatError("channel_count %d exceeds %d" %
                          (h["channel_count"], MAX_CHANNELS))
    # A TENSION node (Rev B) logs per-channel LoadSample records; a motion node
    # logs one Sample per row of 12 + 4*channel_count bytes.
    if h["role"] == ROLE_TENSION:
        if h["sample_record_size"] != LOADSAMPLE_RECORD_SIZE:
            raise FormatError("TENSION sample_record_size %d != LoadSample size %d"
                              % (h["sample_record_size"], LOADSAMPLE_RECORD_SIZE))
    else:
        expect = 12 + 4 * h["channel_count"]
        if h["sample_record_size"] != expect:
            raise FormatError("sample_record_size %d inconsistent with "
                              "channel_count %d (expected %d)" %
                              (h["sample_record_size"], h["channel_count"], expect))

    stored = struct.unpack_from("<I", buf, HEADER_SIZE - 4)[0]
    if crc32(buf[:HEADER_SIZE - 4]) != stored:
        raise FormatError("header CRC-32 mismatch (header corrupt)")
    return h


def parse_footer(buf):
    """Return the footer dict if the tail is a valid footer, else None."""
    if len(buf) < HEADER_SIZE + FOOTER_SIZE:
        return None
    f = buf[-FOOTER_SIZE:]
    if f[0:4] != FOOTER_MAGIC:
        return None
    if crc32(f[:44]) != struct.unpack_from("<I", f, 44)[0]:
        return None
    return {
        "footer_size": struct.unpack_from("<H", f, 4)[0],
        "sample_count": struct.unpack_from("<Q", f, 8)[0],
        "overrun_count": struct.unpack_from("<Q", f, 16)[0],
        "trigger_count": struct.unpack_from("<Q", f, 24)[0],
        "end_utc_us": struct.unpack_from("<q", f, 32)[0],
        "record_area_crc32": struct.unpack_from("<I", f, 40)[0],
    }


def walk_records(area, header, recover=False):
    """Parse records.

    Returns (samples, triggers, timestates, latencies, loadsamples,
    truncated_bytes). `samples` is the motion Sample stream; `loadsamples` is the
    TENSION per-channel stream, a list of (t_us, seq, channel, kN). `latencies` is
    a list of (t_us, max_write_us, burst_count) diagnostic records.
    """
    samples = []
    triggers = []
    timestates = []
    latencies = []
    loadsamples = []
    sample_sz = header["sample_record_size"]
    trig_sz = header["trigger_record_size"] or TRIGGER_RECORD_SIZE
    n = len(area)
    pos = 0
    truncated = 0
    while pos < n:
        rtype = area[pos]
        if rtype == REC_SAMPLE:
            if pos + sample_sz > n:
                truncated = n - pos
                break
            flags = area[pos + 1]
            seq = struct.unpack_from("<H", area, pos + 2)[0]
            t_us = struct.unpack_from("<q", area, pos + 4)[0]
            chans = struct.unpack_from("<%df" % header["channel_count"],
                                       area, pos + 12)
            samples.append((t_us, seq, flags, chans))
            pos += sample_sz
        elif rtype == REC_TRIGGER:
            if pos + trig_sz > n:
                truncated = n - pos
                break
            source = area[pos + 1]
            seq = struct.unpack_from("<H", area, pos + 2)[0]
            t_us = struct.unpack_from("<q", area, pos + 4)[0]
            value = struct.unpack_from("<f", area, pos + 12)[0]
            triggers.append((t_us, seq, source, value))
            pos += trig_sz
        elif rtype == REC_TIMESTATE:
            if pos + TIMESTATE_RECORD_SIZE > n:
                truncated = n - pos
                break
            state = area[pos + 1]
            source = area[pos + 2]
            t_us = struct.unpack_from("<q", area, pos + 4)[0]
            est_err_us = struct.unpack_from("<q", area, pos + 12)[0]
            timestates.append((t_us, state, source, est_err_us))
            pos += TIMESTATE_RECORD_SIZE
        elif rtype == REC_WRITELATENCY:
            if pos + WRITELATENCY_RECORD_SIZE > n:
                truncated = n - pos
                break
            burst_count = struct.unpack_from("<H", area, pos + 2)[0]
            t_us = struct.unpack_from("<q", area, pos + 4)[0]
            max_write_us = struct.unpack_from("<I", area, pos + 12)[0]
            latencies.append((t_us, max_write_us, burst_count))
            pos += WRITELATENCY_RECORD_SIZE
        elif rtype == REC_LOADSAMPLE:
            if pos + LOADSAMPLE_RECORD_SIZE > n:
                truncated = n - pos
                break
            channel = area[pos + 1]
            seq = struct.unpack_from("<H", area, pos + 2)[0]
            t_us = struct.unpack_from("<q", area, pos + 4)[0]
            kN = struct.unpack_from("<f", area, pos + 12)[0]
            loadsamples.append((t_us, seq, channel, kN))
            pos += LOADSAMPLE_RECORD_SIZE
        else:
            if recover:
                # No footer -> power loss: finish()/truncate() never ran, so the
                # tail is the unwritten pre-allocated extent (zeros on a freshly
                # formatted card) or stale data from a previous file. Record
                # types are 1..4, so a 0 (or any non-record byte) marks the end
                # of valid data. Stop here; the records before it are intact and
                # are salvaged (tail recovery, open question #10).
                truncated = n - pos
                break
            # With a footer present the record area is exact, so an unknown type
            # is genuine corruption / misalignment, not an unwritten tail.
            raise FormatError(
                "unknown record type %d at record-area offset %d "
                "(stream corrupt or misaligned)" % (rtype, pos))
    return samples, triggers, timestates, latencies, loadsamples, truncated


def measured_rate(samples):
    """Measured row rate (Hz) from the true per-sample timestamps, or None.

    On a force node the row cadence is the ADS1220's own converter rate (nominal
    2000 SPS +/- oscillator tolerance), not the header's nominal rate, so the real
    rate is (n-1) / (t_last - t_first) over the logged timestamps.
    """
    if len(samples) < 2:
        return None
    span_us = samples[-1][0] - samples[0][0]
    if span_us <= 0:
        return None
    return (len(samples) - 1) * 1_000_000.0 / span_us


def resample(header, samples, rate_hz):
    """Re-grid every channel onto a uniform grid at rate_hz by linear interpolation.

    Returns a list of (t_us, chans) spanning the same [t_first, t_last] as the
    input, so the output is gap-free by construction and the downstream filters
    (which assume uniform sampling) can run on it. Endpoints are preserved.
    """
    cc = header["channel_count"]
    if len(samples) < 2 or rate_hz <= 0:
        return [(s[0], s[3]) for s in samples]
    ts = [s[0] for s in samples]
    t0, t1 = ts[0], ts[-1]
    step_us = 1_000_000.0 / rate_hz
    m = int(round((t1 - t0) / step_us))
    n = len(ts)
    out = []
    j = 0
    for k in range(m + 1):
        tk = t0 + k * step_us
        while j < n - 2 and ts[j + 1] < tk:
            j += 1
        ta, tb = ts[j], ts[j + 1]
        frac = 0.0 if tb == ta else (tk - ta) / (tb - ta)
        if frac < 0.0:
            frac = 0.0
        elif frac > 1.0:
            frac = 1.0
        ca, cb = samples[j][3], samples[j + 1][3]
        chans = tuple(ca[c] + (cb[c] - ca[c]) * frac for c in range(cc))
        out.append((int(round(tk)), chans))
    return out


def find_gaps(samples, row_rate_hz):
    """Return a list of (index, prev_t_us, t_us, missed) timestamp gaps."""
    gaps = []
    if row_rate_hz <= 0 or len(samples) < 2:
        return gaps
    nominal = 1_000_000.0 / row_rate_hz
    for i in range(1, len(samples)):
        dt = samples[i][0] - samples[i - 1][0]
        if dt <= 0:
            gaps.append((i, samples[i - 1][0], samples[i][0], 0))  # non-monotonic
        elif dt > 1.5 * nominal:
            missed = int(round(dt / nominal)) - 1
            gaps.append((i, samples[i - 1][0], samples[i][0], missed))
    return gaps


def rows_for(header, samples):
    """Generate CSV rows (dicts) for the DropLab schema."""
    is_tension = header["role"] == ROLE_TENSION
    names = header["channel_names"]
    cc = header["channel_count"]
    for t_us, _seq, _flags, chans in samples:
        t_s = fmt_time(t_us)
        if is_tension:
            for c in range(cc):
                row = {k: "" for k in CSV_COLUMNS}
                row["node_id"] = names[c] or ("ch%d" % c)
                row["t_s"] = t_s
                row["tension_kN"] = fmt_value(chans[c])
                yield row
        else:
            row = {k: "" for k in CSV_COLUMNS}
            row["node_id"] = header["node_id"] or "NODE"
            row["t_s"] = t_s
            for c in range(cc):
                col = MOTION_NAME_TO_COLUMN.get(names[c])
                if col:
                    row[col] = fmt_value(chans[c])
            yield row


def per_channel_series(header, loadsamples):
    """Group LoadSample readings by channel: {c: [(t_us, kN), ...] sorted by t}."""
    cc = header["channel_count"]
    series = {c: [] for c in range(cc)}
    for t_us, _seq, channel, kN in loadsamples:
        if channel < cc:
            series[channel].append((t_us, kN))
    for c in series:
        series[c].sort(key=lambda p: p[0])
    return series


def channel_measured_rate(pts):
    """Measured rate (Hz) from a channel's own timestamps, or None."""
    if len(pts) < 2:
        return None
    span = pts[-1][0] - pts[0][0]
    if span <= 0:
        return None
    return (len(pts) - 1) * 1_000_000.0 / span


def interp_channel(pts, t_us):
    """Linear interpolation of a sorted (t_us, kN) series at t_us (clamped ends)."""
    if not pts:
        return 0.0
    if t_us <= pts[0][0]:
        return pts[0][1]
    if t_us >= pts[-1][0]:
        return pts[-1][1]
    lo, hi = 0, len(pts) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if pts[mid][0] <= t_us:
            lo = mid
        else:
            hi = mid
    ta, va = pts[lo]
    tb, vb = pts[hi]
    if tb == ta:
        return va
    return va + (vb - va) * ((t_us - ta) / (tb - ta))


def resample_tension(header, loadsamples, grid_rate):
    """Resample every TENSION channel onto ONE common uniform grid.

    The ADS1220s run on independent oscillators (Rev B), so each channel is logged
    on its own timestamps; this re-grids them onto a shared grid so the DropLab CSV
    carries one row per channel per grid time. The grid spans the OVERLAP window
    [max first, min last] so no channel is extrapolated — with aligned channels
    that is the full range and the grid points coincide with the samples (the
    resample is then an identity, values bit-exact). grid_rate defaults to the
    fastest measured channel.

    Returns (rows, rates, grid_rate_used, n_grid) where rows is a list of
    (t_us, channel, kN) and rates is {channel: measured Hz or None}.
    """
    series = per_channel_series(header, loadsamples)
    rates = {c: channel_measured_rate(pts) for c, pts in series.items()}
    present = [c for c in sorted(series) if len(series[c]) >= 1]
    if not present:
        return [], rates, grid_rate or 0.0, 0
    if grid_rate is None or grid_rate <= 0:
        meas = [r for r in rates.values() if r]
        grid_rate = max(meas) if meas else float(header["row_rate_hz"] or 2000)
    t0 = max(series[c][0][0] for c in present)
    t1 = min(series[c][-1][0] for c in present)
    rows = []
    if t1 <= t0:
        # No overlap (degenerate / single sample): emit each channel's own points.
        for c in present:
            for (t_us, kN) in series[c]:
                rows.append((t_us, c, kN))
        rows.sort()
        return rows, rates, grid_rate, len(series[present[0]])
    step = 1_000_000.0 / grid_rate
    n_grid = int(round((t1 - t0) / step)) + 1
    for k in range(n_grid):
        tk = t0 + k * step
        tk_i = int(round(tk))
        for c in present:
            rows.append((tk_i, c, interp_channel(series[c], tk)))
    return rows, rates, grid_rate, n_grid


def convert(path, out, allow_gaps, resample_uniform=False, target_rate=None):
    with open(path, "rb") as fh:
        buf = fh.read()

    header = parse_header(buf)              # fatal on failure
    footer = parse_footer(buf)
    warnings = []
    fatal = False

    if footer is not None:
        area = buf[HEADER_SIZE:len(buf) - FOOTER_SIZE]
        recover = False
    else:
        area = buf[HEADER_SIZE:]
        recover = True
        warnings.append("no valid footer (power loss / truncation): record-area "
                        "CRC and overrun count cannot be checked")

    (samples, triggers, timestates, latencies, loadsamples,
     truncated) = walk_records(area, header, recover=recover)
    if truncated:
        if recover:
            warnings.append(
                "record area truncated at %d trailing byte(s) after the last "
                "complete record — a partial record or the unwritten "
                "pre-allocated tail (power loss); the intact records before it "
                "were salvaged" % truncated)
        else:
            warnings.append("record area truncated: %d trailing byte(s) are a "
                            "partial record and were skipped" % truncated)

    # Record-area CRC (integrity): only possible with a footer.
    if footer is not None:
        if crc32(area) != footer["record_area_crc32"]:
            sys.stderr.write("FATAL: record-area CRC-32 mismatch — the data is "
                             "corrupt (stored %08X, computed %08X)\n" %
                             (footer["record_area_crc32"], crc32(area)))
            return 1  # always fatal, regardless of --allow-gaps

    is_tension = header["role"] == ROLE_TENSION

    writer = csv.DictWriter(out, fieldnames=CSV_COLUMNS)
    writer.writeheader()

    # Per-branch state carried into the report below.
    mrate = None
    resampled_rate = None
    emit_count = 0
    ch_rates = {}          # TENSION: {channel: measured Hz or None}
    grid_rate_used = None  # TENSION: the shared grid rate actually used
    n_grid = 0             # TENSION: rows emitted per channel
    gap_samples = samples  # the stream find_gaps() runs over

    if is_tension:
        # Rev B: the five ADS1220s run on INDEPENDENT internal oscillators (no
        # shared clock), so every channel is logged on its OWN timestamps as a
        # per-channel LoadSample record. The downstream DropLab filters assume a
        # single uniform time grid, so re-grid all channels onto ONE grid here
        # and say so (Rev B requirement). With aligned channels the grid points
        # coincide with the samples and the resample is an identity (bit-exact).
        trows, ch_rates, grid_rate_used, n_grid = resample_tension(
            header, loadsamples, target_rate)
        names = header["channel_names"]
        for t_us, c, kN in trows:
            row = {k: "" for k in CSV_COLUMNS}
            row["node_id"] = names[c] or ("ch%d" % c)
            row["t_s"] = fmt_time(t_us)
            row["tension_kN"] = fmt_value(kN)
            writer.writerow(row)
        emit_count = len(trows)
        # Gaps / dropped samples are judged on the reference channel (channel 0),
        # cast to the (t_us, ...) shape find_gaps() expects.
        series0 = per_channel_series(header, loadsamples).get(0, [])
        gap_samples = [(t_us, 0, 0, ()) for (t_us, _kN) in series0]
    else:
        # Measured (true) row rate from the logged timestamps, and optional
        # resample onto a uniform grid for the downstream filters (OQ#3).
        mrate = measured_rate(samples)
        if resample_uniform and len(samples) >= 2:
            resampled_rate = target_rate if target_rate else mrate
            grid = resample(header, samples, resampled_rate)
            emit_samples = [(t, 0, 0, ch) for (t, ch) in grid]
        else:
            emit_samples = samples
        for row in rows_for(header, emit_samples):
            writer.writerow(row)
        emit_count = len(emit_samples)

    # --- quality report (to stderr) ---
    state = STATE_NAMES.get(header["time_source"], str(header["time_source"]))
    if is_tension:
        sys.stderr.write(
            "converted %d load-sample record(s) over %d channel(s) -> %d CSV "
            "row(s), %d trigger(s), %d time-state(s), %d write-latency record(s); "
            "role=%d rate=%dHz channels=%d timebase=%s est_err=%dus node=%s\n" %
            (len(loadsamples), header["channel_count"], emit_count,
             len(triggers), len(timestates), len(latencies),
             header["role"], header["row_rate_hz"], header["channel_count"],
             state, header["est_time_error_us"], header["node_id"]))
    else:
        sys.stderr.write(
            "converted %d sample record(s), %d trigger(s), %d time-state(s), "
            "%d write-latency record(s); "
            "role=%d rate=%dHz channels=%d timebase=%s est_err=%dus node=%s\n" %
            (len(samples), len(triggers), len(timestates), len(latencies),
             header["role"], header["row_rate_hz"], header["channel_count"],
             state, header["est_time_error_us"], header["node_id"]))
    # Calibration provenance (Rule 8 / item 4): print the exact zero + scale the
    # capture was produced with, or flag it UNCALIBRATED so the values are never
    # mistaken for calibrated kN.
    names = header["channel_names"]
    if header["calibration_in_use"]:
        sys.stderr.write("  calibration: IN USE (id=%s)\n" %
                         (header["calibration_id"] or "?"))
        for c in range(header["channel_count"]):
            z = header["cal_zero"][c]
            s = header["cal_scale"][c]
            if z != 0 or s != 0.0:
                sys.stderr.write("    %s (ch%d): zero=%d scale=%s kN/count\n" %
                                 (names[c] or ("ch%d" % c), c, z, repr(s)))
    else:
        sys.stderr.write("  calibration: UNCALIBRATED — channel values are raw / "
                         "scaled by defaults; do NOT treat as calibrated kN\n")
    if mrate is not None:
        sys.stderr.write("  measured row rate: %.3f Hz (header nominal %d Hz)\n" %
                         (mrate, header["row_rate_hz"]))
    if resampled_rate is not None:
        sys.stderr.write("  resampled to a uniform %.3f Hz grid (%d row(s), "
                         "gap-free)\n" % (resampled_rate, emit_count))
    if is_tension:
        # Rev B independent oscillators: report EACH channel's own measured rate
        # (from the logged per-channel timestamps) next to the rate the firmware
        # measured on-node and stored in the header, then the shared grid used.
        hdr_rates = header["channel_rate_hz"]
        for c in range(header["channel_count"]):
            meas = ch_rates.get(c)
            name = names[c] or ("ch%d" % c)
            meas_s = ("%.3f Hz" % meas) if meas is not None else "n/a (<2 samples)"
            sys.stderr.write("  channel %d (%s) measured rate: %s "
                             "(header on-node %.3f Hz)\n" %
                             (c, name, meas_s, hdr_rates[c]))
        sys.stderr.write("  resampled %d channel(s) onto one uniform %.3f Hz "
                         "grid (%d row(s)/channel); the channels run on "
                         "independent oscillators and are logged on their own "
                         "timestamps\n" %
                         (header["channel_count"], grid_rate_used or 0.0, n_grid))
    if latencies:
        worst = max(l[1] for l in latencies)
        sys.stderr.write("  SD write latency: worst %d us over %d record(s) "
                         "(histogram: tools/adr_report.py)\n" %
                         (worst, len(latencies)))
    for t_us, _seq, source, value in triggers:
        sys.stderr.write("  trigger: source=%s t=%ss value=%g\n" %
                         (TRIGGER_SOURCE_NAMES.get(source, str(source)),
                          fmt_time(t_us), value))
    for t_us, st, source, est_err_us in timestates:
        sys.stderr.write("  time-state: state=%s source=%s t=%ss est_err=%dus\n" %
                         (STATE_NAMES.get(st, str(st)),
                          SOURCE_NAMES.get(source, str(source)),
                          fmt_time(t_us), est_err_us))

    overruns = footer["overrun_count"] if footer is not None else None
    if overruns:
        warnings.append("%d sample(s) were dropped (ring overrun, Rule 4)" % overruns)

    gaps = find_gaps(gap_samples, header["row_rate_hz"])
    for i, prev_t, t, missed in gaps[:20]:
        if missed > 0:
            sys.stderr.write("  gap before sample %d: %ss -> %ss (~%d missed)\n" %
                             (i, fmt_time(prev_t), fmt_time(t), missed))
        else:
            sys.stderr.write("  non-monotonic time at sample %d: %ss -> %ss\n" %
                             (i, fmt_time(prev_t), fmt_time(t)))
    if len(gaps) > 20:
        sys.stderr.write("  ... and %d more gap(s)\n" % (len(gaps) - 20))

    found_overruns = bool(overruns)
    found_gaps = bool(gaps)
    for w in warnings:
        sys.stderr.write("WARNING: %s\n" % w)

    if (found_overruns or found_gaps) and not allow_gaps:
        sys.stderr.write("FAIL: %s found; re-run with --allow-gaps to accept.\n" %
                         " and ".join(
                             ([] if not found_overruns else ["overruns"]) +
                             ([] if not found_gaps else ["timestamp gaps"])))
        fatal = True

    return 1 if fatal else 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Convert an ADIS ADR binary log (v1) to the DropLab CSV schema.")
    ap.add_argument("input", help="path to the binary .bin log")
    ap.add_argument("-o", "--output", help="CSV output path (default: stdout)")
    ap.add_argument("--allow-gaps", action="store_true",
                    help="downgrade overruns and timestamp gaps from fatal to "
                         "warnings (CRC and header errors stay fatal)")
    ap.add_argument("--resample", action="store_true",
                    help="re-grid every channel onto a uniform grid (at the "
                         "measured rate unless --rate is given) by linear "
                         "interpolation, so the gap-free output suits filters "
                         "that assume uniform sampling")
    ap.add_argument("--rate", type=float, default=None,
                    help="target uniform rate in Hz for --resample (default: the "
                         "measured rate)")
    args = ap.parse_args(argv)

    try:
        if args.output:
            with open(args.output, "w", newline="") as out:
                return convert(args.input, out, args.allow_gaps, args.resample,
                               args.rate)
        else:
            return convert(args.input, sys.stdout, args.allow_gaps, args.resample,
                           args.rate)
    except FormatError as e:
        sys.stderr.write("FATAL: %s\n" % e)
        return 1
    except FileNotFoundError:
        sys.stderr.write("FATAL: no such file: %s\n" % args.input)
        return 1


if __name__ == "__main__":
    sys.exit(main())
