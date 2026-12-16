# ADIS ADR bench procedure — acquisition soak & analysis

This is the **operator procedure** for the acquisition / SD-write bench test. It
proves the end-to-end capture path — hardware-timed sampling → ring → writer →
SD, with the trigger and pre/post-trigger windows — records **zero dropped
samples** at the role's full rate, and gives a repeatable way to read the result.

It runs with the **on-target fake sensors** (`-D ADIS_FAKE_SENSORS`), so no
physical sensors or airframe are needed: only a Teensy 4.1 with an SD card and a
USB cable. The fakes produce benign constant values (Rule 11), so this exercises
the *timing and SD writer*, not sensor behaviour.

> **These steps have not been run in this session** — there is no board attached
> to the build environment, so no results are filled in below. Run them on your
> bench and record the numbers in the templates at the end.
>
> This test supports trials. It makes **no airworthiness determination** and
> clears nothing for flight.

---

## 1. Equipment

- Teensy 4.1 with the SD card you intend to fly (the card is part of what is
  under test — write latency is card-specific).
- USB cable to the bench host.
- PlatformIO Core on the host (`pio`), Python 3.8+ for the analysis tools.
- A serial terminal that can log to a file (e.g. `pio device monitor`, `tio`,
  `screen`, PuTTY).

---

## 2. Build & upload (fake sensors on target)

Two fake-sensor envs are provided (they are **not** in `default_envs`, so a plain
`pio run` never ships them):

| Env | Role | Rate | Channels logged |
|-----|------|------|-----------------|
| `adr_struct_fake` | STRUCT | 500 Hz | high-g + IMU + baro (motion) |
| `adr_tension_fake` | TENSION | 2000 Hz | 5 load channels |

Build and upload the one you are testing (Teensy in program mode / press the
button if needed):

```sh
pio run -e adr_tension_fake -t upload      # 2000 Hz, 5 channels  (Procedure B)
# or
pio run -e adr_struct_fake  -t upload      # 500 Hz, motion       (Procedure A)
```

Open the serial monitor (115200 baud):

```sh
pio device monitor -b 115200
```

---

## 3. Procedure A — end-to-end smoke (adr_struct_fake, 500 Hz)

This confirms the whole path works and the file is well-formed before the
high-rate soak. Type each command at the console; expected shape of the reply is
shown.

| # | Command | Expect |
|---|---------|--------|
| 1 | `version` | `ADIS ADR firmware 1.1.0 role=STRUCT` |
| 2 | `selftest` | `sensors: highg:FAKE imu:FAKE baro:FAKE card=ok time_src=…` |
| 3 | `status` | `state=IDLE … overruns=0 sensors: …` — note `card_free_KiB` |
| 4 | `id BENCH-STRUCT` | `id=BENCH-STRUCT` (stamped into the file header + name) |
| 5 | `arm` | `armed, file BENCH-STRUCT_000000.BIN` (index may differ; see note) |
| 6 | `mark` | `mark` — fires a manual trigger, flushes the pre-trigger window |
| — | *wait ~15 s* | LED is the fast "logging" blink (see docs/led-patterns.md) |
| 7 | `disarm` | `disarm` — closes the post-trigger window and the file |
| 8 | `ls` | lists `BENCH-STRUCT_000000.BIN` with a non-zero size |
| 9 | `status` | `state=IDLE overruns=0` |

**File name (see note):** captures are named `<id>_<index>.BIN` — `<id>` is the
node id just set with `id` (here `BENCH-STRUCT`), sanitised and capped at 16
chars, and `<index>` is a monotonic, EEPROM-persisted, 6-digit counter that is
**never reused**. On a freshly formatted card the first capture is `_000000`;
on a reused card the index continues from where the last run left off, so the
number may differ — this is expected and non-destructive (the node opens with
`O_CREAT|O_EXCL` and probes past any existing index, so it can never overwrite
an older capture). If no `id` was set, the id falls back to the role name
(e.g. `STRUCT_000000.BIN`).

**Arm without a mark:** `arm` opens the file and retains pre-trigger history but
does not stream to disk until a trigger (here, `mark`). To log a fixed window
without a trigger, `arm`, `mark`, wait, `disarm`.

**Overruns:** step 9 must show `overruns=0`. Any non-zero value is recorded in
the footer and will be reported by the analysis in §6.

Now offload (§5) and analyse (§6).

---

## 4. Procedure B — 2000 Hz five-channel soak (adr_tension_fake)  ← acceptance

The acceptance target: **60 s at 2000 Hz across five tension channels with zero
overruns on the fitted card.**

| # | Command | Expect |
|---|---------|--------|
| 1 | `version` | `… role=TENSION` |
| 2 | `id BENCH-TENSION` | `id=BENCH-TENSION` |
| 3 | `status` | `state=IDLE overruns=0` — note `card_free_KiB` ≥ ~1500 |
| 4 | `arm` | `armed, file BENCH-TENSION_000000.BIN` (index may differ) |
| 5 | `mark` | `mark` |
| — | *wait 60 s* | leave it logging for a full minute |
| 6 | `disarm` | `disarm` |
| 7 | `status` | `state=IDLE overruns=0` |

Repeat 2–3 times; write latency varies run to run, so a single clean run is not
yet "repeatably clean".

A 60 s tension capture is ~ 2000 × 60 × (12 + 5×4) = **~3.84 MB** plus the
pre/post-trigger window — confirm the card has room at step 3.

---

## 5. Getting the capture off the node

**Primary (recommended): copy from the SD card.** Power down, remove the card,
copy the capture file (`<id>_<index>.BIN`) to the host. This is the only way to
move the binary losslessly and is how a real post-drop card is read.

```sh
cp /path/to/sd/BENCH-STRUCT_000000.BIN ./run1.bin
```

**Serial alternative:** `dump BENCH-STRUCT_000000.BIN` streams the file's **raw bytes** over
the console (it pauses sampling for the duration). This is for a scripted raw
serial reader, **not** a text terminal — a terminal will mangle the binary. Only
use it if you cannot pull the card, and capture with a raw byte logger.

---

## 6. Analysis

Two tools, standard library only:

- `tools/adr2csv.py` — convert to the DropLab CSV and flag integrity problems.
- `tools/adr_report.py` — the bench report: rows vs expected, overruns, largest
  gap, and the SD write-latency histogram.

```sh
# Convert (writes the DropLab CSV; exits non-zero if overruns/gaps are found).
python3 tools/adr2csv.py run1.bin -o run1.csv

# Bench report (give the capture length you ran so "expected" is exact).
python3 tools/adr_report.py run1.bin --duration 60
```

`adr_report.py` prints, and its exit code is non-zero if any problem is found:

- **row count vs expected** — `expected = duration × rate`; the shortfall should
  be 0 (±1 for rounding). A larger shortfall means samples went missing.
- **overruns** — from the footer (Rule 4), authoritative. **Must be 0** to pass.
- **largest timestamp gap** — the biggest step between consecutive sample times;
  at 2000 Hz the nominal step is 500 µs. A gap implies missed samples.
- **SD write-latency histogram** — the per-flush worst write-burst time the
  firmware measured (type-4 records; see docs/log-format.md). This is the
  distribution to watch: if the tail creeps toward the ring's write-latency
  budget (≈0.25 s at the default `kRingSeconds`), overruns are imminent.

**Pass** = `adr_report.py` prints `RESULT: clean` (no overruns, no gaps) on each
of the repeated 60 s runs.

---

## 7. If overruns appear — fix the writer, not the rate

Overruns mean the main loop could not drain the ring to SD fast enough. **Do not
lower the sample rate to hide it** (Rule 3/4). Diagnose with the write-latency
histogram:

1. Read the histogram in the `adr_report.py` output. Overruns correlate with the
   high-latency tail (bursts approaching `kRingSeconds` worth of samples).
2. Likely causes and fixes, in order:
   - **Flush cadence** — the ~1 Hz flush is the heaviest SD write. If flushes are
     the tall bucket, the fix is in the writer/flush scheduling, not the rate.
   - **Card** — a slow or worn card has a long write-latency tail. Try the
     intended flight card; a different card is a different result.
   - **Pre-allocation** — confirm the file is pre-allocated on arm (Rule 7); a
     non-contiguous file forces slow metadata writes mid-capture.
   - **Ring depth** — `kRingSeconds` in `config.h` sizes the slack that absorbs a
     write burst. Increasing it trades RAM2 for tolerance; size it to the card's
     measured worst burst, do not just raise it blindly.
3. Re-run §4 and confirm the histogram tail dropped and overruns are 0.

---

## 8. Result templates

Copy these into the run log and fill them in on the bench.

### Setup

```
Date:                 ____________________
Operator:             ____________________
Firmware version:     1.1.0        git: ____________________
Env / role / rate:    ____________________
SD card (make/model/size):  ____________________
```

### Procedure A — adr_struct_fake smoke

```
version OK ...........  [ ]
selftest sensors=FAKE   [ ]
id set ...............  ____________________
arm -> file ..........  ______________________  (<id>_<index>.BIN)
mark / 15 s / disarm .  [ ]
status overruns ......  ______   (expect 0)
adr2csv exit code ....  ______   (expect 0)
adr_report RESULT ....  ____________________
```

### Procedure B — adr_tension_fake 60 s @ 2000 Hz × 5

```
                         run 1     run 2     run 3
duration (s) ..........  ______    ______    ______
expected sample recs ..  ______    ______    ______
actual sample recs ....  ______    ______    ______
shortfall .............  ______    ______    ______
overruns (footer) .....  ______    ______    ______   <- must be 0
largest gap (us) ......  ______    ______    ______
worst write burst .....  ______    ______    ______
p95 write burst .......  ______    ______    ______
adr_report RESULT .....  ______    ______    ______
```

### Verdict

```
Zero overruns on all repeated 60 s runs?    [ ] yes   [ ] no
If no: histogram tail / suspected cause:    ____________________
Action taken (writer/flush/card/ring):      ____________________
```
