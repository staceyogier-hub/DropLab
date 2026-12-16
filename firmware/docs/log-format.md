# ADIS ADR binary log format (v1)

The on-SD log is a compact, fixed-layout binary stream written by the node and
converted to the DropLab CSV schema on the host by `tools/adr2csv.py`. This file
is the **authoritative specification**: the firmware (`include/core/log_format.h`,
`src/core/log_format.cpp`) and the converter must both match it exactly.

Design goals (firmware Rules 4–7):

- **Fixed-size everything.** The header, every record and the footer have sizes
  known from the header alone, so a reader can walk the file without seeking and
  recover from truncation.
- **Self-describing.** The header carries the role, row rate, channel list,
  timebase source and estimated time error, so the converter needs no out-of-band
  knowledge.
- **Power-loss safe.** The file is pre-allocated on arm and the writer flushes on
  a ~1 Hz schedule, so a power loss on impact costs at most ~1 s of data and
  still leaves a file whose records are readable **without a footer**.
- **Integrity-checked.** A CRC-32 over the whole record area is stored in the
  footer; the header carries its own CRC-32. Both use the standard reflected
  CRC-32 (see below), so the host can verify with `zlib.crc32` and no extra code.
- **Overruns are never hidden** (Rule 4): the ring-buffer overrun count is
  written into the footer.

All integers are **little-endian**. Floats are IEEE-754 **binary32**, little-endian.
Byte offsets below are relative to the start of each structure. Fields are written
explicitly (not by dumping C structs), so the layout is independent of compiler
padding and identical on the node and the host.

---

## File layout

```
+-------------------------------+  offset 0
|  Header (512 bytes)           |
+-------------------------------+  offset 512
|  Record area:                 |
|    sample / trigger records   |  (fixed-size records, any order)
|    ...                        |
+-------------------------------+  offset = 512 + record_area_len
|  Footer (48 bytes)            |  (absent if power was lost before finish())
+-------------------------------+
```

The **record area** is everything between the header and the footer. If the
footer is present, `record_area_len = filesize - 512 - 48`; if it is absent
(truncated / power loss), the record area runs to the end of the file and the
last record may itself be partial.

---

## Header — 512 bytes

512 bytes = one SD sector, which keeps the first data record sector-aligned and
makes pre-allocation tidy. `kHeaderSize = 512`.

| Offset | Size | Type   | Field | Notes |
|-------:|-----:|--------|-------|-------|
| 0   | 4  | char[4] | magic | `"ADR1"` (`0x41 0x44 0x52 0x31`) |
| 4   | 2  | u16 | format_version | `1` |
| 6   | 2  | u16 | header_size | `512` |
| 8   | 4  | u32 | firmware_version | `(major<<16)\|(minor<<8)\|patch` |
| 12  | 2  | u16 | role | `ADIS_ROLE_*` (STRUCT 1, CANOPY 2, EXTRACT 3, TENSION 4) |
| 14  | 2  | u16 | channel_count | number of float channels per sample record |
| 16  | 4  | u32 | row_rate_hz | nominal sample rate (Hz) |
| 20  | 1  | u8  | time_source | `Timebase::State` at capture start (Unlocked 0, Beacon 1, Gnss 2, Holdover 3) |
| 21  | 1  | u8  | flags | bit 0 = calibration-in-use; others reserved 0 |
| 22  | 2  | u16 | sample_record_size | motion roles: `12 + 4*channel_count`; **TENSION (Rev B): `16`** (the per-channel LoadSample record, type 5) |
| 24  | 2  | u16 | trigger_record_size | `16` |
| 26  | 6  | —   | reserved | zero |
| 32  | 8  | i64 | start_utc_us | capture start, UTC microseconds (Rule 6 timebase) |
| 40  | 8  | i64 | est_time_error_us | estimated timebase error, microseconds (Rule 6) |
| 48  | 16 | char[16] | node_id | from the SD calibration file (Rule 8); not NUL-padded if 16 long |
| 64  | 16 | char[16] | calibration_id | calibration set in use, or empty |
| 80  | 192| char[16]×12 | channel_names | one 16-byte name per channel, up to `kMaxChannels = 12` |
| 272 | 48 | i32×12 | cal_zero | per-channel zero count (raw ADC count at zero load); 0 for uncalibrated / non-load channels |
| 320 | 48 | f32×12 | cal_scale | per-channel scale `kN_per_count`; `kN = (raw-zero)*scale`; 0 ⇒ channel not calibrated |
| 368 | 48 | f32×12 | channel_rate_hz | per-channel **measured** sample rate (Hz); **TENSION (Rev B)** only — each ADS1220 runs on its own oscillator, so this is the rate the node measured per channel; 0 for motion roles / unmeasured |
| 416 | 92 | —   | reserved | zero |
| 508 | 4  | u32 | header_crc32 | CRC-32 over header bytes `[0, 508)` |

`time_source` and `est_time_error_us` record which clock disciplined the timebase
and how good it was, per Rule 6. The timebase itself is UTC-seconds-as-double on
the node; the file stores time as **int64 microseconds** so it is exact and gaps
are detectable.

### Channel naming

`channel_names[i]` labels channel `i` of every sample record. For a **TENSION**
node this is the per-channel `node_id` (Rule 5: `SLING-L1`..`SLING-L4`,
`SLING-APEX`), so the converter emits one CSV row per channel. For motion roles
the names are the raw logged quantities (`ax_g`, `ay_g`, `az_g`, `imu_ax_g`,
`imu_ay_g`, `imu_az_g`, `gx_dps`, `gy_dps`, `gz_dps`, `alt_m`); the converter maps
the ones the DropLab schema names (`ax_g`, `ay_g`, `az_g`, `alt_m`) into columns
and leaves the derived columns (`roll/pitch/yaw`, `vz`) blank for host fusion.

### Calibration provenance (Rule 8)

So that a produced CSV carries the numbers it was made with — not an
unverifiable "calibrated" flag — the header records the **exact per-channel
calibration the node used at capture time**: `cal_zero[i]` (raw ADC count at
zero load) and `cal_scale[i]` (`kN_per_count`), with
`kN = (raw - cal_zero) * cal_scale`. For a **TENSION** node these come from the
SD calibration file (Rule 8), channel-for-channel, alongside `calibration_id`
(the calibration set's node id). The `calibration-in-use` flag (byte 21 bit 0)
is set **only when every active load channel actually has a non-zero scale**, so
a capture taken with no (or an incomplete) calibration file is marked
**uncalibrated** rather than silently scaled by defaults that look real. Motion
roles carry no per-channel load calibration, so their `cal_zero`/`cal_scale`
stay zero and the flag stays clear. `tools/adr2csv.py` prints the zero, scale,
channel and calibration id, or a clear `UNCALIBRATED` line.

### Per-channel sample rate (Rev B TENSION)

Rev B wires every ADS1220 CLK pin to ground (R26 = 0 Ω), so each load channel
runs on its **own internal oscillator** (~±2 %) — there is **no shared sample
clock**. Each channel is therefore read and timestamped on **its own DRDY edge**,
and the channels drift relative to one another over a capture. Two consequences
for the format:

- the node logs one **LoadSample** record **per channel** (type 5, below), each
  carrying that channel's own `t_us`, instead of one multi-channel Sample row; and
- `channel_rate_hz[i]` (header, offset 368) carries the **measured** rate the node
  observed on channel `i` (the ADS1220s free-run from power-up, so the node has a
  real per-channel rate by the time it arms). This replaces the Rev A once-a-second
  "channels out of step" cross-check: there is no common clock to be out of step
  with, so the honest artefact is each channel's measured rate, written to the
  header and recomputed by `tools/adr2csv.py` from the logged timestamps.

`tools/adr2csv.py` groups the LoadSample stream by channel and **resamples all
channels onto one uniform time grid** (the downstream DropLab filters assume
uniform sampling), reporting each channel's measured rate and the grid used. When
the channels happen to be aligned (a bench capture with coincident edges) the grid
coincides with the samples and the resample is an identity (values unchanged).

> **UNVERIFIED (Rule 11).** The per-channel DRDY-edge timestamp capture and the
> measured rates have not been exercised on real ADS1220 hardware.

---

## Records

The record area is a sequence of records. The **first byte of every record is its
type**, so a reader identifies a record and its length without any other state:

- type `1` = sample → `sample_record_size` bytes (motion roles; one row, all channels)
- type `2` = trigger → `trigger_record_size` bytes (= 16)
- type `3` = time-state → 24 bytes
- type `4` = write-latency → 16 bytes (diagnostic; not emitted as CSV)
- type `5` = load-sample → 16 bytes (**TENSION (Rev B)**: one per channel, own timestamp)

A capture uses **either** type-1 sample records (motion roles) **or** type-5
load-sample records (TENSION) for its load/motion data, never both; `role` and
`sample_record_size` in the header say which.

### Sample record — `12 + 4*channel_count` bytes

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0 | 1 | u8  | type | `1` |
| 1 | 1 | u8  | flags | per-role valid-channel / sensor flags |
| 2 | 2 | u16 | seq | per-node sample sequence (wraps at 2^16) |
| 4 | 8 | i64 | t_us | sample time, UTC microseconds |
| 12| 4×C | f32[C] | channels | `channel_count` little-endian float32 values |

### Load-sample record — 16 bytes (TENSION, Rev B)

One record **per channel per frame**. Because the ADS1220s run on independent
oscillators (no shared clock), each channel carries its **own** `t_us` (its DRDY
edge), so a 5-channel node emits five of these per acquisition frame. Each is
counted in `sample_count`. `tools/adr2csv.py` groups these by channel and
resamples them onto one uniform grid (see *Per-channel sample rate* above).

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0 | 1 | u8  | type | `5` |
| 1 | 1 | u8  | channel | 0-based load channel index (maps to `channel_names[channel]`) |
| 2 | 2 | u16 | seq | acquisition-frame sequence (wraps at 2^16) |
| 4 | 8 | i64 | t_us | this channel's DRDY-edge time, UTC microseconds |
| 12| 4 | f32 | kN | the channel's load reading (kN if calibrated — see provenance) |

### Trigger record — 16 bytes

Written once when a trigger fires (Rule 7), inline in the stream just before the
flushed pre-trigger history, so its position marks the trigger instant.

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0 | 1 | u8  | type | `2` |
| 1 | 1 | u8  | source | `TriggerSource` (GThreshold 1, KnThreshold 2, Radio 3, Manual 4) |
| 2 | 2 | u16 | seq | sample sequence at the trigger |
| 4 | 8 | i64 | t_us | trigger time, UTC microseconds |
| 12| 4 | f32 | value | crossing value (g or kN); 0 for radio/manual |

### Time-state record — 24 bytes

Written whenever the disciplined timebase's state or estimated error changes
(Rule 6), so the timebase history is recoverable from the file alone.

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0 | 1 | u8  | type | `3` |
| 1 | 1 | u8  | state | `Timebase::State` (Unlocked 0, Beacon 1, Gnss 2, Holdover 3) |
| 2 | 1 | u8  | source | disciplining source (None 0, Rtc 1, Beacon 2, Pps 3) |
| 3 | 1 | —   | reserved | zero |
| 4 | 8 | i64 | t_us | time of the change, UTC microseconds |
| 12| 8 | i64 | est_err_us | estimated timebase error at the change, microseconds |
| 20| 4 | —   | reserved | zero |

### Write-latency record — 16 bytes

A **diagnostic** record the firmware emits once per flush interval (≈1 Hz) while
logging. It carries the worst SD write-burst time observed since the previous
write-latency record, so a bench run's SD write behaviour is recoverable from the
file alone (sample timestamps cannot show it — samples are timestamped at
acquisition in the ISR, not when they reach the card). `tools/adr_report.py`
reads these to build the SD write-latency histogram; `adr2csv.py` skips them (it
emits no CSV row). It is **not** counted in `sample_count`/`trigger_count`, but it
**is** covered by `record_area_crc32` like any other record.

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0 | 1 | u8  | type | `4` |
| 1 | 1 | —   | reserved | zero |
| 2 | 2 | u16 | burst_count | SD write bursts covered by this record |
| 4 | 8 | i64 | t_us | time the record was written, UTC microseconds |
| 12| 4 | u32 | max_write_us | worst single write-burst time in the interval (µs) |

---

## Footer — 48 bytes

Written by `finish()` after the last record. `kFooterSize = 48`.

| Offset | Size | Type | Field | Notes |
|-------:|-----:|------|-------|-------|
| 0  | 4 | char[4] | magic | `"ADRF"` |
| 4  | 2 | u16 | footer_size | `48` |
| 6  | 2 | —   | reserved | zero |
| 8  | 8 | u64 | sample_count | number of sample records |
| 16 | 8 | u64 | overrun_count | ring-buffer overruns — dropped samples, never hidden (Rule 4) |
| 24 | 8 | u64 | trigger_count | number of trigger records |
| 32 | 8 | i64 | end_utc_us | capture end, UTC microseconds |
| 40 | 4 | u32 | record_area_crc32 | CRC-32 over the entire record area |
| 44 | 4 | u32 | footer_crc32 | CRC-32 over footer bytes `[0, 44)` |

A reader that finds no valid footer (truncation / power loss) must still process
every intact record it can parse, stopping at the first short/partial record. It
simply cannot verify `record_area_crc32` or report `overrun_count` in that case.

---

## CRC-32

Standard reflected CRC-32 (polynomial `0xEDB88320`, init `0xFFFFFFFF`, final XOR
`0xFFFFFFFF`, reflected in and out) — the same CRC as Ethernet / zip / PNG and as
Python's `zlib.crc32` / `binascii.crc32`.

Check value: `CRC32("123456789") = 0xCBF43926`.

- `header_crc32` covers header bytes `[0, 508)`.
- `record_area_crc32` covers the whole record area `[512, filesize-48)`.
- `footer_crc32` covers footer bytes `[0, 44)`.

---

## Converter behaviour (`tools/adr2csv.py`)

- Verifies the header CRC; a bad header is fatal.
- Walks records by type; emits the DropLab CSV schema
  `node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN`.
  A **TENSION** file (type-5 LoadSample records) is grouped by channel and
  **resampled onto one uniform time grid** — one row per channel per grid time
  (Rule 5) — because the channels run on independent oscillators; the converter
  reports each channel's measured rate and the grid used. A **motion** file
  (type-1 Sample records) produces one row per sample. Trigger and time-state
  records are reported on stderr, not emitted as CSV rows. Write-latency records
  are skipped (their worst value is summarised on stderr; `tools/adr_report.py`
  histograms them).
- If a footer is present, verifies `record_area_crc32`; a mismatch is **fatal**
  (a corrupted byte is detected).
- Reports the footer `overrun_count` and any **timestamp gaps** (sample spacing
  materially different from `1 / row_rate_hz`). It exits non-zero if either
  overruns or gaps are found, unless `--allow-gaps` is given (which downgrades
  both to warnings). A failed CRC and a bad header are always fatal.
- Copes with a **missing footer**: it processes the intact records and warns that
  integrity (CRC) and overruns could not be checked.
- Recovers a **pre-allocated tail** (power loss, no footer): record types are
  `1..5`, so in recovery mode the converter stops at the first non-record byte
  (the unwritten extent — zeros on a freshly formatted card) and salvages the
  records before it, reporting the ignored tail. See naming/recovery below.

## File naming and power-loss recovery (open question #10)

**Filename.** Each capture is its own file named **`<id>_<index>.BIN`** in the SD
root, where `<id>` is the node's log identity (the SD calibration `node_id` if
set, else the role name; sanitised to `[A-Za-z0-9_-]`, capped at 16 chars — see
`core/log_naming.h`) and `<index>` is a monotonic counter zero-padded to six
digits (more digits if it ever exceeds that; still unique). This follows the
reference scheme (`<nodeId>_<...>`); the UTC start time is carried in the header
(`start_utc_us`), not the filename, because the clock may not be valid at arm.

**One file per capture, never overwritten.** The index is persisted in EEPROM and
advanced per capture, so a watchdog restart mid-capture opens the *next* index (a
second, non-overlapping file). Before opening, the firmware probes past any index
whose file already exists and opens the first free one with `O_CREAT|O_EXCL`, so a
counter wrap or a blank/corrupt EEPROM can **never** truncate an older capture.
(The earlier `ADRLOG%02u.BIN` + `O_TRUNC` scheme could silently overwrite after
100 captures or an EEPROM reset.)

**Pre-allocation and clean close.** On arm the file is pre-allocated to the
worst-case size (`(pretrigger+post) × rate × record_size + header + footer`) so
the on-impact writes land in a contiguous extent (Rule 7). Pre-allocation sets the
file length to that full size, so `LogWriter::finish()` calls `sink.truncate()`
after writing the footer to shrink the file to exactly the bytes written — a
cleanly closed capture ends at the footer with no padding.

**Power-loss recovery.** A power loss on impact skips `finish()`, so that file
keeps its pre-allocated tail (and has no footer). `tools/adr2csv.py` recovers it:
with no valid footer it enters recovery mode, walks the intact records, and stops
at the first non-record byte — the unwritten tail — salvaging everything before
it and reporting the ignored bytes. The ≤ 1 s of data since the last ~1 Hz
`flush()` is the only loss. **Assumption:** a freshly formatted card, whose
unwritten extent reads as zeros (record type `0`, not a valid type). On a *reused*
card the tail may hold stale data whose first byte looks like a valid record type;
recovery then stops at the first byte that does not — still salvaging the intact
prefix, but without the record-area CRC a clean footer would provide. **Format the
card before each drop** (`docs/hardware-day.md`).

**Not hardware-run.** The naming/probe logic and the converter recovery are
host-tested (`test/test_log_naming`, `tools/test_roundtrip.py` case 5).
`FsFile::truncate()` is confirmed from the SdFat 2.3.1 source to set the file size
to the current write position, but has not been exercised on a physical card.
