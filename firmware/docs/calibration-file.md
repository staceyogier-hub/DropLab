# SD calibration file format (`CALIB.TXT`)

**Status:** verified against the implemented parser on the host; **not run on hardware.**
This document is the authoritative specification of the per-unit calibration file. It
matches, byte-for-byte, what `adis::CalibrationStore::applyLine` / `serialise`
(`src/core/calibration.cpp`) actually parse and emit, and how `src/main.cpp` loads it.
If this document and the code ever disagree, the code is right and this document is the
bug (Rule 11 / Rule 12).

---

## 1. Purpose and scope (Rule 8)

Each physical ADR unit needs two things that differ from one board to the next but are
identical across firmware images:

1. **which node it is** on the radio roll-call (its `node_id`), and
2. **how to turn each load channel's raw ADC counts into kN** (per-channel zero + scale).

These are **per-unit** values — they depend on the individual board, its ADS1220
devices and its load cells — so they are **never compiled in**. One firmware image per
role serves every unit of that role; the unit-specific numbers live in a text file on
that unit's SD card. This is hard rule 8.

**What this file does NOT hold** (see §9): trigger thresholds, pre/post-trigger windows,
sample rate, radio parameters, or the pin map. Those are **per-role, build-time**
constants in `include/config.h` and `include/board_pins.h`, identical for every unit of
a role, and nothing reads them from the SD card.

---

## 2. File location and loading

| | |
|---|---|
| **Filename** | `CALIB.TXT` (exactly; upper-case), in the **root** of the SD card |
| **One per card** | each unit's card carries its own `CALIB.TXT`; the `node_id` line inside it is what identifies the unit |
| **When read** | once, in `setup()`, after the card mounts and before the node arms (`loadCalibrationFromSd()`, `src/main.cpp`) |
| **Encoding** | plain ASCII text |
| **Line endings** | LF (`\n`) or CRLF (`\r\n`) — both accepted (the loader splits on `\r\n`) |
| **Size limit** | the whole file is read into a **1024-byte** buffer; anything beyond 1024 bytes (including the terminating NUL) is not read. A full 5-channel file is ~210 bytes, so this is ample, but do not pad the file with large comment blocks. |
| **Missing / empty file** | not an error — the unit keeps its built-in defaults (`node_id` falls back to the role name, all channels uncalibrated). A TENSION unit with no usable calibration will log, but its capture is flagged **UNCALIBRATED** in the header (see §10). |

The loader applies each line in turn. A malformed line is **skipped** and loading
continues with the next line (see §8).

---

## 3. Grammar

```
<file>    ::= <line>*
<line>    ::= <comment> | <blank> | <setting>
<comment> ::= '#' <anything>
<blank>   ::= whitespace only
<setting> ::= 'node_id' <sp> <id>
            | 'zero'    <sp> <channel> <sp> <int>
            | 'scale'   <sp> <channel> <sp> <float>
```

- Keywords are **case-sensitive** and lower-case: `node_id`, `zero`, `scale`.
- Fields are separated by one or more spaces (or tabs).
- Lines are **order-independent**. A later `zero`/`scale`/`node_id` for the same
  target simply overwrites the earlier one.
- Any line whose first non-space character is `#` is a comment. A line that is empty or
  whitespace-only is ignored.
- A recognised keyword with missing, extra-but-unparseable, or out-of-range arguments,
  **or any unrecognised keyword**, makes that line invalid — it is rejected and skipped
  (§8). Unknown keywords are **not** silently tolerated.

---

## 4. Field semantics

### `node_id <id>`
The unit's identity. Up to **16 characters**; a longer value is **truncated to 16**
(the line is still accepted, not rejected). Stored in the 16-byte log-header `node_id`
field and used as the radio roll-call reply id. See §5 for the box-id-vs-channel-id
distinction.

### `zero <ch> <int>`
The raw ADC count that channel `<ch>` reads at **zero applied load** (tare). Signed
32-bit integer. `<ch>` is a **0-based** channel index in `0 .. 4` (`kMaxLoadChannels`
is 5). A channel index outside that range **rejects the line**. Default zero is `0`.

### `scale <ch> <float>`
Channel `<ch>`'s **scale factor in kN per ADC count** (`kN_per_count`). Stored as a
32-bit float; the text is parsed as a double then narrowed. `<ch>` range and rejection
are as for `zero`. Default scale is `0.0`, which means **this channel is not yet
calibrated** (see the calibrated flag below).

### Counts → kN

```
kN = (raw_count - zero_count) * kN_per_count
```

(`CalibrationStore::toKn`, computed in double then narrowed to float.) A reading exactly
at the zero count is exactly `0.0` kN; the conversion is linear and symmetric about the
zero, so a negative swing gives the exact negative kN.

### Calibrated flag

A capture is considered **calibrated** only when **every active load channel has a
non-zero scale**. `calibrated(active)` returns true iff channels `[0, active)` all have
`kN_per_count != 0` **and** `active > 0` (`CalibrationStore::calibrated`). `active` is
the role's load-channel count (`config::kLoadChannels`: 0 for STRUCT, 1 for
CANOPY/EXTRACT, 5 for TENSION). A single uncalibrated active channel flags the **whole**
capture as uncalibrated — it is never silently scaled by a default. This gating is what
sets `calibration_in_use` in the log header (§10).

---

## 5. `node_id` is the box id, not a sling-leg id

This matters for TENSION and is a common source of confusion:

- The `node_id` in `CALIB.TXT` is the **box's roll-call identity** — one entry from
  `config::kExpectedNodeIds` (`PLT-FL/FR/RL/RR`, `LOAD-FL/FR/RL/RR`, `LOAD-CT`,
  `CANOPY`, `EXTRACT`, `TENSION`). A TENSION box's `node_id` is `TENSION`, **not** a
  sling leg. It is the single id the box transmits on the radio roll-call, and the
  `node_id` written into the log-file header.
- The **per-channel CSV row ids** (`SLING-L1`, `SLING-L2`, `SLING-L3`, `SLING-L4`,
  `SLING-APEX`) are **fixed in firmware** (`src/app/sampling.cpp`, `kChannelNames`) and
  are emitted one-per-channel by the host converter. They are **not** in `CALIB.TXT` and
  are **not** radio ids. The calibration file's `zero`/`scale` lines address those
  channels by their 0-based **index** (0 = `SLING-L1` … 4 = `SLING-APEX`), not by name.

So: the calibration file sets the box's one `node_id` plus the zero/scale for each
indexed channel; the converter labels the channels `SLING-*` on its own.

> **Roll-call recognition.** The field holds up to 16 characters, but to be recognised
> on the roll-call the `node_id` must **exactly equal** one of the `kExpectedNodeIds`
> entries (all ≤ 8 characters today). A longer or non-roster id will still log fine — it
> just will not match a roll-call slot. Do not invent new roster ids here without also
> adding them to `config::kExpectedNodeIds`.

---

## 6. How the numbers are obtained (console workflow)

The zero and scale are captured on the bench through the serial console (parser in
`include/core/console_parser.h`), then written out to `CALIB.TXT`:

| Command | Effect |
|---|---|
| `cal zero <ch>` | capture the **current** raw count on channel `<ch>` as its zero (tare with no load) |
| `cal set <ch> <kN_per_count>` | set channel `<ch>`'s scale from a known-load check |
| `cal [show]` | print the current calibration (the same text the file uses) |

`serialise()` emits the canonical form, which is what `cal show` prints and what you save
as `CALIB.TXT`:

```
# ADIS calibration
node_id <id|UNSET>
zero 0 <count>
scale 0 <kN_per_count>
zero 1 <count>
scale 1 <kN_per_count>
...                      (all kMaxLoadChannels=5 channels, 0..4)
```

`serialise()` always writes **all five** channels, even for roles that use fewer; the
extra `zero`/`scale` lines for inactive channels are harmless and ignored by the
conversion (an inactive channel never contributes to the calibrated flag either). `%.8g`
is used for the scale, which round-trips a 32-bit float exactly.

---

## 7. Examples by role

Numbers below are **illustrative only** — the real zero/scale are per-unit and must be
measured on the actual board and load cells (see §11).

### STRUCT (no load channels)
Only the identity is needed; there are no load channels to calibrate.

```
# ADIS calibration
node_id PLT-FL
```

### CANOPY / EXTRACT (one load channel, index 0)

```
# ADIS calibration — canopy mains load link
node_id CANOPY
zero  0 1200
scale 0 0.00045210
```

### TENSION (five load channels, indices 0..4 = SLING-L1..SLING-APEX)

```
# ADIS calibration — tension box, 5 sling legs
node_id TENSION
zero  0 1180      # SLING-L1
scale 0 0.00045210
zero  1 1205      # SLING-L2
scale 1 0.00044980
zero  2 1194      # SLING-L3
scale 2 0.00045330
zero  3 1211      # SLING-L4
scale 3 0.00044870
zero  4 1176      # SLING-APEX
scale 4 0.00046010
```

Those five channels log out as the CSV node_ids `SLING-L1 … SLING-APEX` (from firmware),
while the **box** answers the roll-call as `TENSION`.

---

## 8. Malformed-line handling

`applyLine()` returns:

- **true** for a comment, a blank line, or a setting it applied successfully;
- **false** for a line it recognised as a setting but could **not** apply — a missing or
  unparseable argument (`zero` with no channel/count), an out-of-range channel
  (`scale 9 0.1`), or an **unknown keyword** (`frobnicate 1`).

**At SD load time** (`loadCalibrationFromSd`), a `false` line is currently **skipped
silently** — the loader does not abort and does not print a diagnostic; the remaining
lines still apply. The practical consequence: a typo on a `scale` line leaves that
channel at scale 0 (uncalibrated), which then flags the whole capture UNCALIBRATED in the
header rather than failing loudly. Check the result with `cal show` after editing a
card. (A louder load-time report is a candidate improvement — see §11 — but is not
implemented today, and this document describes the behaviour as it is.)

---

## 9. What is deliberately NOT in this file

These are **per-role, build-time** settings, identical for every unit of a role, and are
**not** read from `CALIB.TXT`:

| Setting | Where it lives | Why not per-unit |
|---|---|---|
| G trigger threshold (`kTrigGThresholdDefault`) | `include/config.h` (per-role) | a property of the drop/rig and role, not the individual board |
| kN trigger threshold (`kTrigKnThresholdDefault`) | `include/config.h` (per-role) | same |
| Trigger re-trigger debounce (`kTriggerDebounceMs`) | `include/config.h` (per-role) | same |
| Pre/post-trigger windows (`kPretriggerSeconds`, `kPostTriggerSeconds`) | `include/config.h` (per-role) | sizing is a role decision (also bounds RAM) |
| Sample rate / sensor set / role | `include/config.h` via the `ADIS_ROLE` build flag | defines the image |
| Radio frequency / bandwidth / TX power | `include/config.h` | regulatory + link, per fleet not per unit |
| Pin map | `include/board_pins.h` (from the KiCad connection lists) | per board revision, enforced by `tools/test_pins.py` |

> **Correction of record:** earlier notes in this repo described the trigger thresholds
> as "SD-overridable per unit". That was inaccurate — there is no threshold keyword in
> the parser and `main.cpp` never sets a threshold from the calibration file. Thresholds
> are per-role build-time defaults. This section is the authoritative statement.

If per-unit threshold tuning is ever genuinely needed, it would be an **extension** of
this format (a new keyword) plumbed into `NodeConfig`, with its own parser branch and
test — not something the current file supports.

---

## 10. Provenance into the log header

What the unit actually used is recorded in the binary log header (v1) so a capture is
self-describing and the analyst can see exactly how counts became kN:

- `node_id` — the loaded `node_id` (or the role name if none was set);
- `calibration_id` — the same id, recorded as the calibration source;
- per-channel `cal_zero` (i32 ×, header offset 272) and `cal_scale` (f32 ×, offset 320)
  — the exact zero/scale the node applied;
- `calibration_in_use` — set **only** when every active load channel has a non-zero
  scale (§4). An uncalibrated capture is flagged, never silently scaled by defaults.

`tools/adr2csv.py` prints this provenance (channel/zero/scale/id) or a clear
`UNCALIBRATED` line when the flag is not set.

---

## 11. Not hardware-run / possible extensions

- **Not hardware-run.** The parser, the counts→kN maths and the round-trip are
  host-tested (`test/test_calibration/`); the **values** in any real `CALIB.TXT` can only
  be obtained and checked on the physical board with known loads. Do not treat the
  illustrative numbers in §7 as real.
- **Possible extensions (not implemented):** a load-time diagnostic for rejected lines
  (§8); a per-channel full-scale / overrange hint; a calibration date/operator comment
  convention; per-unit threshold overrides (§9). Any of these would need a parser branch,
  a serialise branch and a host test before use (Rules 9, 11, 12).
</content>
</invoke>
