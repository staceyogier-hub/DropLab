#!/usr/bin/env python3
"""End-to-end test: "what is sampled is what comes out", per role.

Builds tools/make_waveform_capture.cpp against the REAL acquisition path
(src/app/sampling.cpp + the core ring/pre-trigger/trigger/log code) once per
role, feeds each role KNOWN WAVEFORMS through fake sensors, converts the
produced binary with tools/adr2csv.py, and checks the CSV against the sensor
ground truth the generator recorded. It verifies, for every sampling role:

  Item 2 — content:
    * the CSV header line is EXACTLY the DropLab schema;
    * every channel's waveform lands in the right column, with the right sign
      and units (bit-exact float32 vs the fed value);
    * channels that have no column (imu/gyro) do not leak into one;
    * columns with no fitted sensor are BLANK, not zero;
    * the step appears at t = 2.000 s within one sample period;
    * a TENSION capture emits one node_id per channel and all channels of a
      sample share one t_s (no per-channel start skew leaks into t_s);
    * the row count matches the real sample rate (gap-free, == logged count).

  Item 3 — fault injection, each with a check:
    * writer stalled longer than the ring absorbs -> overrun counted, written to
      the footer, reported by adr2csv with a NON-ZERO exit;
    * power cut mid-file -> readable to the last write (footer-less), exit 0;
    * one corrupted byte -> record-area CRC failure, FATAL (exit 1);
    * card full -> logging stops cleanly, file closed, state reported; the
      partial file still converts.

  Item 4 — calibration provenance:
    * a capture made with a calibration file carries the exact zero/scale/
      channel/node id it used, and adr2csv prints them;
    * a capture with no calibration file is marked UNCALIBRATED in the header.

  Item 5 — the produced CSV loads against the documented DropLab schema.

Standard library only. Run from anywhere:  python3 tools/test_end_to_end.py
"""

import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # firmware/
ADR2CSV = os.path.join(ROOT, "tools", "adr2csv.py")
GEN_SRC = os.path.join(ROOT, "tools", "make_waveform_capture.cpp")

SRCS = [
    "src/core/log_format.cpp", "src/core/log_writer.cpp",
    "src/core/node_state.cpp", "src/core/triggers.cpp",
    "src/core/calibration.cpp", "src/core/timebase.cpp",
    "src/app/sampling.cpp", "tools/make_waveform_capture.cpp",
]

ROLES = {1: "struct", 2: "canopy", 3: "extract", 4: "tension"}
ROLE_TENSION = 4

HEADER_SIZE = 512
FOOTER_SIZE = 48

# The exact DropLab schema header line (firmware/CLAUDE.md + sample_record.h).
EXPECT_HEADER = ("node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,"
                 "alt_m,vz_mps,tension_kN")
# Motion channel name -> CSV column (must mirror adr2csv.MOTION_NAME_TO_COLUMN).
MOTION_NAME_TO_COLUMN = {"ax_g": "ax_g", "ay_g": "ay_g", "az_g": "az_g",
                         "alt_m": "alt_m"}
# Columns that must always be blank on every row (derived downstream / N/A).
ALWAYS_BLANK_MOTION = ["roll_deg", "pitch_deg", "yaw_deg", "vz_mps", "tension_kN"]
ALWAYS_BLANK_TENSION = ["ax_g", "ay_g", "az_g", "roll_deg", "pitch_deg",
                        "yaw_deg", "alt_m", "vz_mps"]

_fails = 0


def check(cond, msg):
    global _fails
    if cond:
        print("  ok: " + msg)
    else:
        _fails += 1
        print("  FAIL: " + msg)


def f32(x):
    """Narrow to float32 so two values compare bit-exactly at float32 width."""
    return struct.unpack("<f", struct.pack("<f", float(x)))[0]


def parse_t_us(s):
    sign = -1 if s.startswith("-") else 1
    s = s.lstrip("-")
    whole, _, frac = s.partition(".")
    frac = (frac + "000000")[:6]
    return sign * (int(whole) * 1_000_000 + int(frac))


def build_generator(role, workdir):
    exe = os.path.join(workdir, "gen_%d" % role)
    cmd = (["g++", "-std=gnu++17", "-O2", "-Wall", "-Wextra", "-I", "include",
            "-D", "ADIS_ROLE=%d" % role] +
           [os.path.join(ROOT, s) for s in SRCS] + ["-o", exe])
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stderr)
        raise SystemExit("generator build failed for role %d" % role)
    return exe


def run_gen(exe, prefix, mode):
    r = subprocess.run([exe, prefix, mode], capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stderr)
        raise SystemExit("generator run failed: %s %s" % (exe, mode))


def run_adr2csv(bin_path, csv_path, allow_gaps=False):
    cmd = [sys.executable, ADR2CSV, bin_path, "-o", csv_path]
    if allow_gaps:
        cmd.append("--allow-gaps")
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stderr


def read_csv_lines(path):
    with open(path) as fh:
        return [ln.rstrip("\n") for ln in fh]


def parse_csv(path):
    lines = read_csv_lines(path)
    header = lines[0].split(",")
    rows = [dict(zip(header, ln.split(","))) for ln in lines[1:] if ln]
    return lines[0], rows


def parse_truth(path):
    meta = {}
    names = []
    cals = {}
    truth = {}          # t_us -> [float32, ...]
    rates = {}          # channel -> (expected_hz, measured_hz) from the generator
    meta["skew_tol"] = "0"
    with open(path) as fh:
        for ln in fh:
            parts = ln.split()
            if not parts:
                continue
            if parts[0] == "META":
                for kv in parts[1:]:
                    k, _, v = kv.partition("=")
                    meta[k] = v
            elif parts[0] == "NAMES":
                names = parts[1:]
            elif parts[0] == "CAL":
                cals[int(parts[1])] = (int(parts[2]), f32(parts[3]))
            elif parts[0] == "SKEW":
                meta["skew_tol"] = parts[1]
            elif parts[0] == "RATE":
                rates[int(parts[1])] = (float(parts[2]), float(parts[3]))
            elif parts[0] == "S":
                t_us = int(parts[2])
                truth[t_us] = [f32(v) for v in parts[3:]]
    return meta, names, cals, truth, rates


# --------------------------------------------------------------------------
def check_content(role, lines, rows, meta, names, truth, aligned=True):
    is_tension = (role == ROLE_TENSION)
    period_us = int(meta["period_us"])
    rate = int(meta["rate"])
    logged = int(meta["logged"])
    step_index = int(meta["step_index"])
    tag = ROLES[role]
    # A TENSION capture (Rev B) logs one LoadSample PER CHANNEL per frame, so the
    # file holds channel_count records per distinct frame; adr2csv resamples the
    # per-channel series onto one grid and emits one row per channel per grid time.
    cc = len(names) if is_tension else 1

    # Header line is EXACTLY the schema.
    check(lines[0] == EXPECT_HEADER, "[%s] CSV header is exactly the DropLab schema" % tag)

    # Every CSV cell equals the sampled value, in the right column/sign/units.
    bad = 0
    leaked_blank = 0
    if is_tension:
        name_to_chan = {n: c for c, n in enumerate(names)}
        for row in rows:
            t_us = parse_t_us(row["t_s"])
            c = name_to_chan.get(row["node_id"])
            if c is None:
                bad += 1
                continue
            # When the channels are ALIGNED (normal mode) the one-grid resample is
            # an identity: every grid time coincides with a logged frame and the
            # value is bit-exact. When the channels are SKEWED, adr2csv interpolates
            # onto the shared grid, so values are not bit-exact and are checked
            # structurally by the skew test instead.
            if aligned:
                if t_us not in truth or f32(row["tension_kN"]) != truth[t_us][c]:
                    bad += 1
            for col in ALWAYS_BLANK_TENSION:
                if row[col] != "":
                    leaked_blank += 1
        if aligned:
            check(bad == 0, "[%s] every tension_kN cell == the sampled value "
                            "(right column, sign, units)" % tag)
        check(leaked_blank == 0, "[%s] motion/derived columns are BLANK on "
                                 "tension rows (not zero)" % tag)
    else:
        col_for_chan = {c: MOTION_NAME_TO_COLUMN.get(n) for c, n in enumerate(names)}
        for row in rows:
            t_us = parse_t_us(row["t_s"])
            if t_us not in truth:
                bad += 1
                continue
            for c, col in col_for_chan.items():
                if col and f32(row[col]) != truth[t_us][c]:
                    bad += 1
            for col in ALWAYS_BLANK_MOTION:
                if row[col] != "":
                    leaked_blank += 1
        check(bad == 0, "[%s] every motion cell (ax/ay/az/alt) == the sampled "
                        "value (right column, sign, units)" % tag)
        check(leaked_blank == 0, "[%s] roll/pitch/yaw/vz/tension columns are "
                                 "BLANK (not zero); imu/gyro do not leak into a column" % tag)

    # Step appears at t = 2.000 s within one sample period (stepped channel = 2).
    # Only when the grid coincides with the logged frames (aligned channels); a
    # skewed capture is resampled onto an offset grid, so the step time is checked
    # from adr2csv's trigger report in the skew test instead.
    step_t = step_index * period_us
    prev_t = (step_index - 1) * period_us
    if aligned:
        if is_tension:
            stepped_name = names[2]
            at = [r for r in rows if r["node_id"] == stepped_name and parse_t_us(r["t_s"]) == step_t]
            before = [r for r in rows if r["node_id"] == stepped_name and parse_t_us(r["t_s"]) == prev_t]
            col = "tension_kN"
        else:
            at = [r for r in rows if parse_t_us(r["t_s"]) == step_t]
            before = [r for r in rows if parse_t_us(r["t_s"]) == prev_t]
            col = "az_g"
        stepped_ok = (len(at) == 1 and len(before) == 1 and
                      f32(at[0][col]) == truth[step_t][2] and
                      f32(before[0][col]) == truth[prev_t][2] and
                      truth[step_t][2] != truth[prev_t][2])
        check(stepped_ok, "[%s] step lands exactly at t=2.000000 (one sample before "
                          "holds the pre-step level)" % tag)
        check(len(at) >= 1 and ("%d.%06d" % (step_t // 1_000_000, step_t % 1_000_000)) == "2.000000",
              "[%s] a sample exists at t=2.000000" % tag)

    # Distinct grid/sample times: gap-free at exactly the sample period.
    t_list = sorted({parse_t_us(r["t_s"]) for r in rows})
    gapfree = all((t_list[i] - t_list[i - 1]) == period_us for i in range(1, len(t_list)))
    check(gapfree, "[%s] sample times are gap-free at exactly 1/%d s" % (tag, rate))
    # One CSV row per channel per distinct time (TENSION: cc channels; motion: 1).
    check(len(rows) == len(t_list) * cc,
          "[%s] CSV rows (%d) == distinct times (%d) x channels (%d)"
          % (tag, len(rows), len(t_list), cc))
    if aligned:
        # Aligned: the grid coincides with the logged frames, so the distinct-time
        # count equals the logged frame count (logged records / channels).
        check(len(t_list) == logged // cc,
              "[%s] distinct time count %d == logged frames %d (records %d / %d ch)"
              % (tag, len(t_list), logged // cc, logged, cc))
    span_rows = round((t_list[-1] - t_list[0]) / period_us) + 1
    check(abs(len(t_list) - span_rows) <= 1,
          "[%s] row count == duration x rate to within one row (%d vs %d)"
          % (tag, len(t_list), span_rows))

    if is_tension:
        # One node_id per channel, and every channel of a sample shares one t_s
        # (the per-channel start skew never leaks into t_s).
        per_t = {}
        for r in rows:
            per_t.setdefault(parse_t_us(r["t_s"]), set()).add(r["node_id"])
        all_five = all(s == set(names) for s in per_t.values())
        check(all_five, "[tension] every sample has one row per channel "
                        "(SLING-L1..SLING-APEX), all sharing one t_s")
        check(sorted(set().union(*per_t.values())) == sorted(names),
              "[tension] node_id set is exactly the %d channel ids" % len(names))


def check_schema_loads(lines, rows, role):
    """Item 5: the CSV loads against the documented DropLab schema."""
    tag = ROLES[role]
    cols = lines[0].split(",")
    check(cols == EXPECT_HEADER.split(","),
          "[%s] schema: 11 columns in the documented order" % tag)
    # t_s is a monotonic non-decreasing number; node_id non-empty; numeric cells
    # parse as floats (blanks allowed).
    ok = True
    last = None
    for r in rows:
        if not r["node_id"]:
            ok = False
            break
        t = float(r["t_s"])
        if last is not None and t < last:
            ok = False
            break
        last = t
        for col in cols[2:]:
            if r[col] != "":
                float(r[col])  # raises if not parseable
    check(ok, "[%s] schema: node_id present, t_s non-decreasing, numeric cells "
              "parse (loads without edits)" % tag)


# --------------------------------------------------------------------------
def test_role_normal(role, exe, workdir):
    tag = ROLES[role]
    print("role %d (%s): normal capture" % (role, tag))
    prefix = os.path.join(workdir, "%s_normal" % tag)
    run_gen(exe, prefix, "normal")  # TENSION "normal" = calibrated; nocal tested separately
    rc, rep = run_adr2csv(prefix + ".bin", prefix + ".csv")
    check(rc == 0, "[%s] adr2csv exits 0 on a clean capture" % tag)
    hdr, rows = parse_csv(prefix + ".csv")
    meta, names, cals, truth, rates = parse_truth(prefix + ".truth")
    lines = read_csv_lines(prefix + ".csv")
    check_content(role, lines, rows, meta, names, truth, aligned=True)
    check_schema_loads(lines, rows, role)
    return prefix


def test_role_skew(role, exe, workdir):
    """TENSION Rev B: the five ADS1220s run on independent oscillators, so each
    channel is logged on its own timestamps and adr2csv must resample them onto
    ONE grid. This drives distinct per-channel rates and verifies the converter
    reports each one and still produces a single shared time grid."""
    tag = ROLES[role]
    print("role %d (%s): skewed per-channel rates -> one-grid resample" % (role, tag))
    prefix = os.path.join(workdir, "%s_skew" % tag)
    run_gen(exe, prefix, "skew")
    rc, rep = run_adr2csv(prefix + ".bin", prefix + ".csv")
    check(rc == 0, "[%s-skew] adr2csv exits 0 on a skewed capture" % tag)
    hdr, rows = parse_csv(prefix + ".csv")
    meta, names, cals, truth, rates = parse_truth(prefix + ".truth")
    lines = read_csv_lines(prefix + ".csv")

    # Structural checks (one grid, one row/channel/time, blanks) but NOT bit-exact.
    check_content(role, lines, rows, meta, names, truth, aligned=False)

    # The channels really are on distinct rates (truth model) ...
    meas = {c: rates[c][1] for c in rates}
    distinct = len({round(v, 1) for v in meas.values()}) == len(meas)
    decreasing = all(meas[c] > meas[c + 1] for c in range(len(meas) - 1))
    spread = max(meas.values()) - min(meas.values())
    check(distinct and decreasing and spread > 50.0,
          "[%s-skew] the five channels run on distinct, decreasing rates "
          "(%.1f..%.1f Hz, spread %.1f)"
          % (tag, max(meas.values()), min(meas.values()), spread))

    # ... adr2csv reports EACH channel's measured rate (from the logged per-channel
    # timestamps), matching the generator's model to <1 Hz.
    rate_ok = 0
    for c in range(len(names)):
        want = meas[c]
        token = "channel %d (%s) measured rate: %.3f Hz" % (c, names[c], want)
        if token in rep:
            rate_ok += 1
    check(rate_ok == len(names),
          "[%s-skew] adr2csv reports each channel's own measured rate (%d/%d)"
          % (tag, rate_ok, len(names)))

    # ... and says it resampled them onto ONE grid.
    check("onto one uniform" in rep and "independent oscillators" in rep,
          "[%s-skew] adr2csv states it resampled all channels onto one grid" % tag)

    # The header carries the per-channel on-node measured rate (non-zero, distinct).
    h = read_header(prefix + ".bin")
    hdr_rates = h["channel_rate_hz"][:len(names)]
    check(all(r > 0 for r in hdr_rates) and
          all(abs(hdr_rates[c] - meas[c]) < 1.0 for c in range(len(names))),
          "[%s-skew] header channel_rate_hz carries each channel's measured rate" % tag)

    # The trigger record still carries the true frame time t=2.000000 (it is NOT
    # resampled), so the event time survives the independent-oscillator design.
    check("t=2.000000s" in rep,
          "[%s-skew] the trigger keeps its true time t=2.000000 (not resampled)" % tag)
    return prefix


def test_calibration(exe, workdir):
    print("role 4 (tension): calibration provenance (item 4)")
    # Calibrated capture: header carries the exact zero/scale, adr2csv prints them.
    cal_pre = os.path.join(workdir, "tension_cal")
    run_gen(exe, cal_pre, "normal")
    rc, rep = run_adr2csv(cal_pre + ".bin", cal_pre + ".csv")
    meta, names, cals, truth, rates = parse_truth(cal_pre + ".truth")
    hdr = read_header(cal_pre + ".bin")
    check(hdr["calibration_in_use"], "[cal] calibrated capture marks calibration_in_use")
    zmatch = all(hdr["cal_zero"][c] == cals[c][0] for c in cals)
    smatch = all(f32(hdr["cal_scale"][c]) == cals[c][1] for c in cals)
    check(zmatch and smatch, "[cal] header carries the exact per-channel zero + scale used")
    check("calibration: IN USE" in rep, "[cal] adr2csv prints calibration IN USE")
    printed = all(("zero=%d" % cals[c][0]) in rep for c in cals)
    check(printed, "[cal] adr2csv prints each channel's zero count")
    check("id=TENS-UNIT-1" in rep, "[cal] adr2csv prints the calibration/node id")
    check(names[0] in rep and "scale=" in rep, "[cal] adr2csv prints channel id + scale")

    # Uncalibrated capture: marked UNCALIBRATED, not scaled by defaults.
    nc_pre = os.path.join(workdir, "tension_nocal")
    run_gen(exe, nc_pre, "nocal")
    rc, rep = run_adr2csv(nc_pre + ".bin", nc_pre + ".csv")
    hdr = read_header(nc_pre + ".bin")
    check(not hdr["calibration_in_use"], "[nocal] uncalibrated capture clears calibration_in_use")
    check("UNCALIBRATED" in rep, "[nocal] adr2csv marks the capture UNCALIBRATED")
    check(all(z == 0 for z in hdr["cal_zero"]) and all(s == 0.0 for s in hdr["cal_scale"]),
          "[nocal] no per-channel zero/scale recorded (not defaults that look real)")


def read_header(bin_path):
    with open(bin_path, "rb") as fh:
        buf = fh.read(HEADER_SIZE)
    h = {}
    h["role"] = struct.unpack_from("<H", buf, 12)[0]
    h["channel_count"] = struct.unpack_from("<H", buf, 14)[0]
    h["calibration_in_use"] = bool(buf[21] & 0x01)
    h["cal_zero"] = list(struct.unpack_from("<12i", buf, 272))
    h["cal_scale"] = list(struct.unpack_from("<12f", buf, 320))
    h["channel_rate_hz"] = list(struct.unpack_from("<12f", buf, 368))
    return h


def test_faults(exe, workdir):
    tag = "tension"
    print("role 4 (%s): fault injection (item 3)" % tag)

    # Overrun: writer stalled longer than the ring absorbs.
    ov = os.path.join(workdir, "ovr")
    run_gen(exe, ov, "overrun")
    meta, _, _, _, _ = parse_truth(ov + ".truth")
    check(int(meta["overruns"]) > 0, "[overrun] generator counted ring overruns")
    foot = read_footer(ov + ".bin")
    check(foot is not None and foot["overrun_count"] == int(meta["overruns"]),
          "[overrun] the overrun count is written into the file footer")
    rc, rep = run_adr2csv(ov + ".bin", ov + ".csv")
    check(rc != 0, "[overrun] adr2csv exits NON-ZERO on a capture with overruns")
    check("dropped" in rep and "overrun" in rep.lower(),
          "[overrun] adr2csv reports the dropped samples")
    rc2, _ = run_adr2csv(ov + ".bin", ov + ".csv", allow_gaps=True)
    check(rc2 == 0, "[overrun] --allow-gaps downgrades it to a warning (exit 0)")

    # Power cut: truncate off the footer and a tail of records.
    pc = os.path.join(workdir, "powercut")
    run_gen(exe, pc, "normal")
    with open(pc + ".bin", "rb") as fh:
        full = fh.read()
    # Drop the footer + a whole number of records (TENSION now logs 16-byte
    # LoadSample records, so cut on a 16-byte boundary to land between records).
    sample_sz = 16  # kLoadSampleRecordSize
    cut = full[:len(full) - FOOTER_SIZE - 2000 * sample_sz]
    with open(pc + "_cut.bin", "wb") as fh:
        fh.write(cut)
    rc, rep = run_adr2csv(pc + "_cut.bin", pc + "_cut.csv")
    _, rows = parse_csv(pc + "_cut.csv")
    check(rc == 0, "[powercut] a footer-less (truncated) file still converts (exit 0)")
    check(len(rows) > 0 and "no valid footer" in rep,
          "[powercut] records up to the last write are recovered, footer loss warned")

    # Corrupt byte: flip one byte in the record area -> record-area CRC fatal.
    cb = os.path.join(workdir, "corrupt")
    run_gen(exe, cb, "normal")
    with open(cb + ".bin", "rb") as fh:
        data = bytearray(fh.read())
    pos = HEADER_SIZE + 40  # inside the first record, clear of header/footer
    data[pos] ^= 0x01
    with open(cb + "_bad.bin", "wb") as fh:
        fh.write(data)
    rc, rep = run_adr2csv(cb + "_bad.bin", cb + "_bad.csv")
    check(rc == 1 and "CRC" in rep, "[corrupt] a single flipped byte is caught by "
                                    "the record-area CRC and is FATAL (exit 1)")

    # Card full: the sink fills mid-capture.
    cf = os.path.join(workdir, "cardfull")
    run_gen(exe, cf, "cardfull")
    meta, _, _, _, _ = parse_truth(cf + ".truth")
    check(meta["card_full"] == "1", "[cardfull] the node detected the full card and "
                                    "stopped the capture (state reported)")
    size = os.path.getsize(cf + ".bin")
    check(size > HEADER_SIZE, "[cardfull] the file was written and closed (header + records)")
    rc, rep = run_adr2csv(cf + ".bin", cf + ".csv")
    _, rows = parse_csv(cf + ".csv")
    check(rc == 0 and len(rows) > 0, "[cardfull] the partial file still converts")


def read_footer(bin_path):
    with open(bin_path, "rb") as fh:
        buf = fh.read()
    if len(buf) < HEADER_SIZE + FOOTER_SIZE:
        return None
    f = buf[-FOOTER_SIZE:]
    if f[0:4] != b"ADRF":
        return None
    return {"overrun_count": struct.unpack_from("<Q", f, 16)[0]}


def main():
    print("=== end-to-end: what is sampled is what comes out (per role) ===")
    with tempfile.TemporaryDirectory() as workdir:
        exes = {}
        for role in ROLES:
            exes[role] = build_generator(role, workdir)
        for role in ROLES:
            test_role_normal(role, exes[role], workdir)
        test_role_skew(ROLE_TENSION, exes[ROLE_TENSION], workdir)
        test_calibration(exes[ROLE_TENSION], workdir)
        test_faults(exes[ROLE_TENSION], workdir)
    print()
    if _fails:
        print("FAILED: %d check(s) failed" % _fails)
        return 1
    print("PASS: all end-to-end checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
