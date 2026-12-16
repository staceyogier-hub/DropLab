# ADIS ADR firmware — verification report

**Status: verified against the design on a computer. It has NOT run on the
hardware.** Nothing in this document should be read as qualifying, clearing or
approving the firmware for flight. Every result below was produced by building
and running host code in a cloud container; no Teensy, no sensor, no radio and
no SD card were in the loop. The purpose of this report is to say exactly what
*was* checked, what *was not*, and what has to happen on the bench before any of
it can be trusted.

> **Rev B reconciliation (12 Dec 2026) — read before the rounds below.** The
> rounds **V1–V8** were run against the earlier design (source commit `507fd57`),
> which assumed a **shared ADS1220 clock** (Teensy pin 33 FlexPWM) and a
> **channel-0 DRDY shared sample clock** with a once-a-second "channels out of
> step" cross-check (`core/channel_sync.h`, `test_channel_sync`). The
> authoritative KiCad **ADR Rev B** design removed all of that: the load breakout
> is the **Olimex BB‑ADS1220** with CLK tied to ground, so every ADS1220 runs on
> its **own internal oscillator** (~±2 %). The firmware now gives each TENSION
> channel its **own DRDY interrupt** (pins 15/23/24/25/28) and its **own timestamp
> per sample**, writes a per-channel **`LoadSample`** record (type 5) and a
> per-channel measured rate in the header (`channel_rate_hz[12]`), and
> `tools/adr2csv.py` resamples the channels onto one uniform grid. `channel_sync.h`
> and `test_channel_sync` were **deleted** and replaced by `test_channel_rate`
> (per-channel rate) and `test_dock_state` (the new Rev B dock/charge interlock);
> pin 33 (`ADC_CLK_T`) is **spare** and the default build never drives it. Where a
> round or an UNVERIFIED item below mentions the shared clock or the cross-check,
> read it as **superseded** by this note; **UNVERIFIED items 5 and 7 are restated
> for Rev B** in §(UNVERIFIED list). The V1–V8 prose is kept verbatim as the record
> of what commit `507fd57` checked; the Rev B firmware is re-gated by `make test`
> (now including `tools/test_pins_revb.py` and `tools/test_ads1220_clock.py`) and
> awaits its own numbered report once it has a frozen commit.

- **Source commit:** `507fd57` (`claude/adr-firmware`), parent `a43a8f9`.
- **Build host:** PlatformIO Core 6.2.0, Teensy platform, `teensy41` board; host
  tests with g++ in the `native` env.
- **Reproduction:** `git clone … && git checkout 507fd57 && cd firmware &&
  make build-all && make test` (plus the two fake-sensor envs, see below).

> **A note on the V-numbering.** One `V#` per validation prompt, **eight** in
> all (V1–V8). The repository carries no `V#` labels, so the rounds below are
> reconstructed, in order, from the git history and the findings already recorded
> in `CLAUDE.md`. The two early application-layer rounds (node application +
> control link + ADS1220 driver, and the Sync Master + bus split + DRDY) are
> folded into a single V3 to land on eight. If a particular validation prompt
> mapped to a different round than shown here — especially the early ones
> (V1–V3) — say which and I will re-split; the content of each round is fixed,
> only the index moves.

---

## 1. What was checked in each verification round, and the result

Every "result" here means a host build/test run, not a hardware observation.

### V1 — Acquisition core on the host (commit `7f6acfb`)
**Checked:** the SPSC ring buffer (overrun counting), the pre-trigger history
window, the sample scheduler, the versioned binary log format + streaming
`LogWriter` with CRC-32, and the HAL interfaces + fakes — all compiled and
unit-tested in the `native` env.
**Result:** host unit tests pass; `tools/test_roundtrip.py` shows a
firmware-written file converting back bit-exact for values and exact to the
microsecond for time. **Not on hardware:** no real SD card, no real sample clock.

### V2 — Disciplined UTC timebase, Rule 6 (commit `53bc20d`, hardened in `173b183`)
**Checked:** PPS/beacon least-squares fit with outlier rejection; holdover with a
growing error bound; the UNLOCKED/BEACON/GNSS/HOLDOVER state machine with logged
source changes; and (added in the audit round) a **lock-free double-buffered
model publish** so the sampling ISR can never read a half-updated affine model.
**Result (host sim, 30 ppm fast, 0.003 ppm/s drift):** locked error 8.1 µs
(≪ 100 µs target); after PPS loss the reported bound stays above the true error
for 10 min (true 574 µs vs reported 3728 µs at 600 s); a single 10 ms-off pulse
is rejected; worst backward step across all transitions is **0 µs**.
`test_timebase`, `test_timebase_wrap`, `test_timebase_discontinuity` pass.
**Not on hardware:** the PPS-edge capture ISR, the DS3231 set path, and the
beacon-carries-UTC plumbing are not written; the fit is driven by fake edges.

### V3 — Node + Sync Master application layer (commits `bc2fa4b`, `c2d683b`, `89fe132`)
**Checked:** the node capture state machine (IDLE/CONFIG/ARMED/LOGGING/POST/
OFFLOAD, arm refusals, pre/post windows, re-arm onto a fresh file); the trigger
engine (G/kN/radio/manual; fires on the first over-threshold sample with a
time-based re-trigger debounce — see V9); the SD calibration
store (Rule 8); the console parser; the LoRa control packet codec + link
(CRC-16 frame, sequence de-dup, roll-call); the ADS1220 register/command/
sign-extension helpers; the Sync Master controller (absolute-UTC arm gating,
arm/trigger/disarm interlocks, send-3×-under-one-sequence, transmit inhibit,
0xAE roll-call, OLED model, boot-safe radio-off); the SPI/SPI1 bus split with a
debug-build assertion trapping any main-loop SPI touch after arming; the
force-node DRDY sample-clock model; and the once-a-second 5-channel data-ready
cross-check.
**Result:** `test_node_state`, `test_trigger`, `test_calibration`,
`test_console`, `test_radio`, `test_ads1220`, `test_syncmaster`,
`test_channel_sync` (at commit `507fd57`; **deleted in Rev B** — replaced by
`test_channel_rate` + `test_dock_state`, see the Rev B note above),
`test_radio_logging` pass; the radio-during-logging suite
shows an hour of beacon/roll-call traffic concurrent with 2000 Hz logging causing
**zero** late/missed samples and zero overruns on SPI1, and misses when both are
forced onto one bus (the bus split is load-bearing). **Not on hardware:** the
control-packet layout is a reconstruction (Rule 10); ADS1220 register values are
from the datasheet, not read back from a chip; DRDY interrupt attach, START/SYNC
skew, the ≥50 %-period read budget and the bus-guard assertion are all
host-modelled.

### V4 — Pin map vs KiCad connection lists (commit `0c82d42`)
**Checked:** every `include/board_pins.h` constant against the restored KiCad
connection lists for both boards (`hardware/ADR_carrier_connections.csv`,
`hardware/SyncMaster_connections.csv`), via `tools/pins_from_csv.py` +
`tools/dump_pins.cpp` + `tools/test_pins.py`.
**Result:** every node and Sync Master net matches the CSV (both boards); this
round also fixed the Sync Master radio bus (it is on the primary SPI, not SPI1).
**Not on hardware:** CSV-confirmed on paper only — no net has been
continuity-checked on a physical board.

### V5 — Sampling-path timing audit (commit `173b183`)
**Checked:** that the sample timestamp is taken in the ISR (not the loop); the
32→64-bit `micros()` wrap extension; monotonic time across the wrap; and the
Timebase model torn-read race (fixed with the double-buffer publish from V2).
**Result:** `test_timebase_wrap` proves the extender is monotonic where a naive
counter wraps; `test_timebase_discontinuity::test_model_publish_is_atomic`
proves the model swap is atomic. **Finding carried forward:** the
sampling-interrupt NVIC priority is *not* set (both schedulers run at the Teensy
default 128) — deliberately not guessed; must be chosen and bench-validated.

### V6 — Radio protocol both ends + spectrum + node TX inhibit (commit `7341337`)
**Checked:** typed-hex golden vectors (arm/trigger/sync + reply, byte-for-byte);
six named safety behaviours; the spectrum/EIRP/PSD budget vs the ACMA LIPD
915–928 MHz digital-modulation rows; the beacon-latency constant vs the airtime
formula; the roll-call "shows non-answering nodes / never falsely reports all
armed"; and a new **node transmit inhibit** (default INHIBITED, persisted in
EEPROM, single choke in `NodeLink::transmit`).
**Result:** `test_golden_vectors`, `test_radio_safety`, `test_spectrum` pass.
Computed (at 20 dBm, set in V9): EIRP 21.5 dBm (141 mW) ≪ 1 W, PSD 0.847 mW/3 kHz
≪ 25 mW/3 kHz,
occupied 919.65–920.15 MHz inside 915–928; arm/trigger/disarm reach all 12 nodes
under a 30 %-loss link; corrupt/replayed/wrong-magic frames rejected; two nodes
on one beacon agree to 1.0 µs. **Not on hardware:** all airtimes and the agree
figure are from the model; the RFM95W register init is still a stub; the fixed
TX/RX processing delay is not in the latency constant.

### V7 — End-to-end "what is sampled is what comes out" (commit `a43a8f9`)
**Checked:** per role, known waveforms fed through the **real** sampling → ring →
pre-trigger → trigger → `LogWriter` path (fake sensors), converted with
`adr2csv.py`, and every CSV cell checked against sensor ground truth (column,
sign, units; imu/gyro never leak; blanks blank-not-zero), the step landing at
exactly t=2.000000, one `node_id` per TENSION channel sharing one `t_s`, a
gap-free row count matching the real rate, calibration provenance travelling in
the header, and four fault paths (overrun, power-cut, corrupt byte, card-full).
**Result:** `tools/test_end_to_end.py` passes for all four roles. Two real gaps
were found and fixed in this round (see §2). **Not on hardware:** fake waveform
sensors; no real converter rate, no real card.

### V8 — This pass: mutation testing + final verification (commits `507fd57`, `4da0d88`)
**Checked (mutation testing):** twelve deliberate faults were injected one at a
time; each was caught by the existing suite and then reverted. All twelve were
caught — no test-coverage gaps were found, so no new tests were required for the
mutation stage. The twelve and the test that caught each:

| # | Deliberate fault | Caught by |
|---|---|---|
| a | Swap two bytes of the ADS1220 config burst | `test_ads1220::test_register_values_match_our_configuration` |
| b | Sign-extend so `0x800000` reads positive | `test_ads1220::test_raw_from_bytes_sign_extends` |
| c | CRC init `0xFFFF`→`0x0000` | `test_golden_vectors` CRC check-value + empty/single-byte + all golden vectors |
| d | Swap epoch byte order in the sync packet | `test_golden_vectors::test_golden_arm/trigger/sync` |
| e | Ring buffer drops oldest silently (no overrun count) | `test_ring_buffer::test_full_and_overruns_counted` |
| f | Timestamp in the main loop (at drain) not the ISR | `tools/test_end_to_end.py` (pre-trigger flush collapses to one tick: cell/step/row-count fail) |
| g | Move `CS_LOAD` 14→15 | `tools/test_pins.py` (pin-15 collision + CS_LOAD mismatch) |
| h | Remove the transmit-inhibit check | `test_radio_safety` inhibit + single-choke tests |
| i | Let a bad-CRC packet through | `test_radio_safety::test_single_bit_flip_never_arms_triggers_disarms` |
| j | Shorten the pre-trigger window by one sample | `test_pretrigger` length/foreach/copyout tests |
| k | µs wrap produces a backwards timestamp | `test_timebase_wrap::test_extender_monotonic_where_naive_wraps` |
| l | Swap `ay`/`az` columns in `adr2csv.py` | `tools/test_end_to_end.py` (motion-cell + step-location) |

**Checked (final pass):** fresh-clone build of every environment, full test gate,
warning count, flash/RAM, and firmware binary hashes (§3). **One defect fixed**
this round (see §2, the last `-Wformat-truncation`). **Not on hardware:** still
nothing has run on a Teensy.

### V9 — Reconciliation against the restored reference + owner decisions (2026-12-11)

**Checked:** the original reference firmware was re-provided and committed frozen
in `reference/firmware/` (`ADR_Firmware.ino`, `SyncMaster.ino`, `config.h`,
`RingBuffer.h`, `README.md`); `reference/PROVENANCE.md` holds the full
reconciliation. The firmware **matches the reference on every shared contract**:
control packet proven byte-for-byte (5-vector A/T/S/P/D diff of `encode()` vs the
reference `broadcast()` — identical), CSV row schema, node state machine,
`vz = -vDown` (descent negative), pre-trigger ring semantics, pin map, and the
role/rate enums. This closes open questions #1, #2 (command packet), #4.

**Applied (owner decisions):** four divergences were adopted after presenting the
trade-offs —
1. pre/post-trigger windows → reference **3.0 s / 12.0 s** (`config.h`,
   `node_state.h`). RAM2-free on the 2000 Hz roles drops 49.5 % → **28.2 %**
   (147,744 B), just under the 30 % guideline — an accepted trade. STRUCT 80.3 %,
   TENSION 57.9 %.
2. trigger defaults → reference **2.5 g / 5.0 kN**, and the debounce mechanism
   changed from a 2-consecutive-sample deglitch to the reference's **time-based
   50 ms re-trigger lockout**. **Behaviour consequence (intended):** a trigger now
   fires on the **first** over-threshold sample — there is no single-sample spike
   deglitch, matching the reference (a false capture is cheap; a missed transient
   is not). Validate noise immunity on real sensor data (added to the UNVERIFIED
   list). The thresholds are **per-role build-time** constants in `config.h`; they
   are **not** in the per-unit SD file (`CALIB.TXT` holds node_id + load zero/scale
   only — see `docs/calibration-file.md`).
3. LoRa TX power 14 → **20 dBm** (reference value, for link margin). EIRP 21.5 dBm
   (141 mW) ≪ 1 W (8.5 dB under); PSD 0.847 mW/3 kHz ≪ 25 mW/3 kHz (~29× under) —
   still well inside the ACMA 915-928 digital-modulation rows. **Requires** the
   RFM95W PA_BOOST/PaDac high-power path in the (still-unwritten) SX127x driver,
   and raises TX current. Channel kept at 919.9 MHz / BW500 (in-band, unlike the
   reference's edge-of-band 915.0 nominal).
4. attitude **and** vz confirmed **host-side** (not fused on the node), closing
   open question #5 per Rule 3.

The roll-call (`config::kExpectedNodeIds`) was also renamed from the `ADR-01..11`
placeholders to the reference scheme — `PLT-FL/FR/RL/RR`, `LOAD-FL/FR/RL/RR`,
`LOAD-CT`, `CANOPY`, `EXTRACT` — and a 12th entry, `TENSION`, was added for the
load-link tension box (it answers the roll-call with that one radio id and logs
its sling legs as separate `SLING-*` CSV rows). A `static_assert` ties the array
length to `kExpectedNodeCount` (now 12). OQ #9 naming resolved; the SD
calibration-file format remains open.

Divergences **not** adopted / noted: the node `0xAE` roll-call reply is this
firmware's own extension (kept by owner decision; the reference node never
transmits); `ROLE_CAMSYNC` (reference role 4) is documented, not implemented. The
`test_golden_vectors` reply fixture still uses an illustrative `ADR-07` id to pin
the wire bytes — that is a codec fixture, not a roster entry, left unchanged so
the pinned bytes/CRC stay stable.

**Result:** all five production images (plus the two fake-sensor images) build at
`-Wall -Wextra` with **zero warnings**; the full `make test` gate is **green**
(all Unity suites — the trigger and node-state suites rewritten to the fire-on-
first semantics, net coverage increased — plus round-trip, resample, end-to-end
and pin checks). A fail-first check confirmed a single over-threshold sample now
fires where the old 2-sample code did not. The end-to-end row count (7002 ≈ 3.5 s)
and the step at exactly t=2.000000 are unchanged, because only ~2 s of pre-step
data exists to fill the larger window. **Not on hardware:** nothing has run on a
Teensy; the +20 dBm PA path and the trigger's real-world noise immunity are
bench items.

### V10 — Post-reconciliation hardening (open questions #10, #12, roll-call)
Three honesty/correctness defects in the capture lifecycle and the timebase /
roll-call plumbing, each found while closing a remaining open question, each
fixed with a test that fails without the fix (details in §2 items 7–9 and the §3
V9-hash resolution notes). (1) **OQ#10** — non-destructive `<id>_<index>.BIN`
naming + `finish()` truncate-to-footer + converter tail recovery, so captures can
no longer overwrite each other or read back as corrupt (`test_log_naming`,
`test_roundtrip.py` case 5). (2) **OQ#12 (host slice)** — the boot RTC anchor is
gated on a real `hal::IRtc` reading, so an undisciplined clock reports honest
"unknown" time instead of a fabricated ±1 s (`test_time_anchor`); the PPS ISR,
DS3231 driver and `kBeaconRadioLatencyS` confirmation remain hardware/datasheet
items. (3) **Roll-call identity** — a node answers only with a recognised roster
id and otherwise stays silent, never masquerading as `PLT-FL` or colliding in
slot 0 (`test_radio_safety`). **Result:** `make test` **149/149** across 23 Unity
suites + the five integration checks, exit 0; all five production images build at
`-Wall -Wextra` with zero warnings. **Not on hardware.**

---

## 2. Defects found during verification, their hardware effect, and the fix

Each of these was a real defect in the firmware that the verification work
surfaced. "Hardware effect" is what it would have done had it not been found.

1. **Card-full / failed SD write was undetected** (found in V7).
   *Where:* `src/main.cpp` ignored the return of `LogWriter::begin()`,
   `Sampler::drainToWriter()` and `LogWriter::flush()`.
   *Hardware effect:* a card that filled mid-drop would have left the node in
   LOGGING, LED and state "healthy", while writing nothing — the whole point of
   the drop silently lost (a Rule 4 violation).
   *Fix:* a sticky `LogWriter::writeFailed()` latch (host-tested by
   `test_log_writer_cardfull`); `main.cpp` now raises a fault and refuses to log
   on a failed arm-time `begin()`, and stops the capture cleanly (best-effort
   footer, file closed, walk to IDLE) on a mid-capture failure.

2. **Calibration provenance was an unverifiable flag** (found in V7).
   *Where:* the log header carried only a `calibration_in_use` bit, set merely
   because a node id had been loaded.
   *Hardware effect:* a capture scaled by default (wrong) calibration would look
   calibrated downstream — silently wrong kN, not an obvious failure.
   *Fix:* the header (v1, additively, in reserved bytes 272–367) now carries the
   exact per-channel `cal_zero`/`cal_scale` used; `calibration_in_use` is set
   only when every active load channel has a real non-zero scale; `adr2csv.py`
   prints the zero/scale/id or a clear `UNCALIBRATED` line.

3. **Node had no transmit inhibit** (found in V6).
   *Where:* only the Sync Master could inhibit transmit; the node's 0xAE reply
   path went straight to the radio HAL.
   *Hardware effect:* a node could transmit a roll-call reply in or near an
   aircraft, where RF transmission may be prohibited.
   *Fix:* `NodeLink` owns a transmit inhibit (default **INHIBITED**),
   `NodeLink::transmit()` is the single choke, `main.cpp` persists it in EEPROM
   (survives a watchdog restart) and lifts it only once a valid master command is
   heard; receive is never gated. Proven by `test_radio_safety`.

4. **Timebase model torn read** (found in V5).
   *Where:* the sampling ISR read the affine model while the main loop rewrote
   it field-by-field.
   *Hardware effect:* a sample taken mid-update could be stamped with a spliced
   (half-old, half-new) model — an occasional wrong timestamp with no error flag.
   *Fix:* lock-free double-buffer publish (`adoptModel`), mirroring the ring
   buffer's SPSC doctrine; `test_model_publish_is_atomic`. *(Hardware-day item:
   the future PPS-edge driver must serialise its adopt against the beacon adopt.)*

5. **Sync Master radio on the wrong bus** (found in V4).
   *Where:* `board_pins.h` had the Sync Master radio on SPI1.
   *Hardware effect:* the Sync Master (which samples nothing) would have driven
   the radio on pins that don't match its KiCad net — a board that could not talk
   to its own radio.
   *Fix:* reconciled to the primary SPI per `SyncMaster_connections.csv`; LED
   moved off pin 13.

6. **Last `-Wformat-truncation` warning** (found and fixed in V8, this pass).
   *Where:* `src/core/master_app.cpp:437`, `renderDisplay()` formatted the GNSS
   satellite count and timebase source with `%d` into a 22-byte (21 visible) OLED
   line; after the `"GNSS LOCK sat="` prefix only 8 bytes remained.
   *Hardware effect:* benign for a real GNSS fix (counts ≤ ~60), but a corrupt
   `satellites` value would be chopped mid-number on the Sync Master status line.
   *Fix (V8):* clamp both counters to bounded ranges (satellites 0..99, source
   0..9) before formatting — a no-op for every real value. Added
   `test_display_satellite_count_is_bounded` (fails without the clamp, passes
   with it). This silenced the warning in the five optimised `pio run` firmware
   images (at `-O2`/`-Os` value-range propagation sees the clamp).
   *Completed (follow-up):* the clamp alone did **not** silence the **native
   host-test build** (`pio test -e native`, `-O0`): without range propagation the
   compiler still assumed the clamped `int` could be a large negative (reported
   range `[-2147483648, 9]` — upper bound caught, lower missed) and warned on all
   three `snprintf` calls. Fixed by holding each clamped counter in an
   `unsigned char` and printing it with the matching `%hhu` length modifier,
   which bounds the directive to three digits (0..255) **by type alone**, with no
   VRP needed, so it is warning-free at every optimisation level. The clamp is
   kept (it still bounds the *displayed* value to 0..99 / 0..9); display output is
   unchanged for all real values. All seven firmware images **and** the native
   host-test build now compile clean at `-Wall -Wextra` (verified this session:
   `pio run` and `pio test -e native` each report `0` on `grep -c warning:`).

7. **Log file overwrite + unreadable captures** (found closing open question #10).
   *Where:* captures were named `ADRLOG%02u.BIN` and opened `O_TRUNC`; the index
   wrapped (mod 100), and `preAllocate()` leaves zero-padding after the footer.
   *Hardware effect:* two faults. After 100 captures a fresh drop would silently
   **overwrite an older capture** (Rule 4). And the converter read the pre-allocated
   tail, mistook a clean capture for a power-loss file and failed on the padding —
   so **every normal capture would have been reported corrupt** (masked on the host
   because `MemoryLogSink` does not pre-allocate).
   *Fix:* non-destructive `<id>_<index>.BIN` naming with a monotonic
   EEPROM-persisted index + `O_CREAT|O_EXCL` + probe-past-existing
   (`core/log_naming.h`); `LogWriter::finish()` truncates to the footer; and
   `adr2csv.py` recovers a footer-less power-loss file by stopping at the unwritten
   tail and salvaging the intact records. Host-tested by `test_log_naming` (10
   cases) and `test_roundtrip.py` case 5. SdFat `truncate()` is source-confirmed,
   not hardware-run.

8. **Boot timebase anchor overstated time quality** (found closing open question
   #12). *Where:* `src/main.cpp` and `src/syncmaster.cpp` called
   `g_time.onRtc(tick, 0.0)` unconditionally at boot, with no real DS3231 read.
   *Hardware effect:* `onRtc` adopts the RTC error bound (`kRtcErrorS`, ±1 s), so a
   node with neither GNSS nor beacon would stamp its header `est_time_error_us =
   1,000,000` — RTC-grade time — for a fabricated 1970 epoch, when the honest bound
   is the "unknown" sentinel (1e9 s). An analyst could have trusted ±1 s to
   correlate the drop with other instruments.
   *Fix:* `anchorFromRtc()` (`core/time_anchor.h`) feeds `onRtc()` only on a valid
   `hal::IRtc::readUtc()`; `NullRtc` fails until the DS3231 driver exists, so the
   clock keeps its honest "unknown" bound. Host-tested by `test_time_anchor`.

9. **Un-provisioned node masqueraded on the roll-call** (found closing the
   `kNodeIndex` item, OQ#2/#9). *Where:* `src/main.cpp` used a `kNodeIndex=0`
   placeholder for the 0xAE reply slot.
   *Hardware effect:* a node with no SD `node_id` replied **as `PLT-FL`** (a false
   "present" for that platform corner in the master's roll-call), and an unrostered
   id was coerced into **slot 0**, colliding with `PLT-FL`'s real reply.
   *Fix (owner decision 2026-12-12):* `rollCallReplyPlan()` (`core/radio_link.cpp`)
   answers only with a recognised roster id; an un-provisioned/unrostered node stays
   **silent** (still receives + logs; the master shows it non-answering). `kNodeIndex`
   / `nodeRollCallId()` removed. Host-tested by `test_radio_safety`
   (`test_rollcall_silent_*`, `test_rollcall_replies_in_assigned_slot_for_rostered_id`).

---

## 3. Final build & test (fresh clone, commit `507fd57`)

Done from a clean `git clone` into a new folder, `git checkout 507fd57`.

### Build — all 7 images, warnings
`pio run -e adr_struct -e adr_canopy -e adr_extract -e adr_tension -e syncmaster
-e adr_struct_fake -e adr_tension_fake` → all **SUCCESS**.
**Warning count at `-Wall -Wextra` on project `src/`: 0** (`grep -c warning:`
over the full build log = 0). Target met.

### Flash / RAM per environment (teensy_size, Teensy 4.1: 8 MB flash, 512 KiB RAM1 DTCM, 512 KiB RAM2 OCRAM)

| Env | FLASH used (code+data+hdr) | RAM1 free (stack) | RAM2 used | RAM2 free |
|-----|---------------------------|-------------------|-----------|-----------|
| adr_struct (500 Hz) | 148,476 B | 350,208 B | 103,520 B | 420,768 B (80.3 %) |
| adr_canopy (2000 Hz) | 148,476 B | 350,208 B | 376,544 B | 147,744 B (28.2 %) |
| adr_extract (2000 Hz) | 148,476 B | 350,208 B | 376,544 B | 147,744 B (28.2 %) |
| adr_tension (2000 Hz) | 151,548 B | 350,144 B | 220,512 B | 303,776 B (57.9 %) |
| syncmaster | 91,132 B | 408,928 B | 12,416 B | 511,872 B (97.6 %) |
| adr_struct_fake | 148,476 B | 350,208 B | 103,520 B | 420,768 B (80.3 %) |
| adr_tension_fake | 148,476 B | 350,144 B | 220,512 B | 303,776 B (57.9 %) |

(Figures are the V9 build with `PRETRIGGER_S = 3.0 s`; the earlier V1–V8 build at
commit `507fd57` used 2.0 s — see V9.) Flash is ~2 % of the 8 MB part on every
image. RAM2 holds the acquisition buffers (`DMAMEM`); the worst case
(canopy/extract) leaves 28.2 % of RAM2 free (147,744 B) — just under the 30 %
guideline, an accepted trade for the 3.0 s pre-trigger window.
**"RAM1 free (stack)" is the teensy_size "free for local variables"
figure** — it counts FASTRUN code copied into DTCM, so it is lower than the
hand-figure previously in `CLAUDE.md` (which is corrected to match this build).

### Tests — full gate (`make test`), fresh clone
- **Unity host suites (`pio test -e native`): 130 / 130 passed** across 21 suites.
- `tools/test_roundtrip.py`: **ALL ROUND-TRIP CHECKS PASSED** (clean capture
  bit-exact; truncated file still readable; corrupted byte fatal; gap reported).
- `tools/test_resample.py`: **passed** — 2 % fast → measured 2040.00 Hz, 2 % slow
  → 1960.00 Hz, both mapped to a uniform grid.
- `tools/test_end_to_end.py`: **PASS: all end-to-end checks passed** (all four
  roles).
- `tools/test_pins.py`: **ALL PIN CHECKS PASSED (both boards)**.
- `tools/adr_report.py --selftest`: **PASSED**.

### Firmware binary SHA-256 — V1–V8 build (commit `507fd57`, PRETRIGGER_S 2.0 s)
The flashable `firmware.hex` is the authoritative artefact. It is **reproducible**
— rebuilding from a clone at a *different path* produced identical `.hex` hashes
for the two envs re-tested (`adr_struct`, `syncmaster`). The `.elf` embeds
absolute debug paths and is therefore **build-specific** (its hash changes with
the build directory); it is listed for completeness only. **These hashes are
superseded by the V9 build below** — the reconciliation changed all five images
(the config decisions changed the four node images; the roll-call rename then
changed the Sync Master image as well).

| Env | SHA-256 of `firmware.hex` |
|-----|---------------------------|
| adr_struct | `76cf49f53441ba22dfa9af26e72739135151c30b9c17a329ed4e6f4ce0c2fc04` |
| adr_canopy | `d83552280388f11354f9fe0babd8f27c458db5de74b12347baa3a7915e4678f6` |
| adr_extract | `d8d24eeff0bba8dc9e33493718ff411d5319c1adc6312beaac27d912152f91e5` |
| adr_tension | `fb17fa83c8dcce4e44e2cd74f064c052a7ccd3bab85811d4db432cbf8f569947` |
| syncmaster | `2d576c4dfbd374c62af61ecb566d75e3c75a6111b410a2e2d9ec019b60c573ac` |
| adr_struct_fake | `0980371795605cdd0553e4d82560a43cd128588ba616280ac6cb57ce5cb0e3bf` |
| adr_tension_fake | `fbf496d53e00563f150bff3312bca7cd8ee2d374ccbdecb9534a45ffd9aeafa1` |

`.elf` SHA-256 (build-specific, path `…/droplab-verify2`): adr_struct
`6aa2043a…c959b47`, adr_canopy `582a09c8…b363668`, adr_extract `2c43482a…932d9cbe`,
adr_tension `60e127fb…e39202d15`, syncmaster `82e8bd5a…9477902d`, adr_struct_fake
`15cf7f53…eb58c488`, adr_tension_fake `7438dd3f…f2a796d0`.

### Firmware binary SHA-256 — V9 build (the current reconciliation)
Reproducible `.hex` of the five production images after the full V9 reconciliation
(3.0 s/12.0 s windows, 2.5 g/5.0 kN + 50 ms debounce, 20 dBm, the roll-call rename
to the reference scheme, **and** the added `TENSION` roll-call entry, count 12).
All five differ from the V1–V8 build — the roster changes touch the Sync Master
image too. The table was refreshed four more times after V9: once for the
`master_app.cpp` host-build warning fix (Sync Master only), once for the
open-question-#10 log-naming / tail-recovery change (all five — it adds two
virtual methods, `truncate()`/`exists()`, to `hal::ILogSink`, changing the sink
vtable in every image that instantiates a sink), once for the open-question-#12
RTC-anchor honesty fix (all five — the shared boot path in `src/main.cpp`, linked
by all four `adr_*` images, and `src/syncmaster.cpp`), and once for the roll-call
identity honesty fix below (all five — `src/core/radio_link.cpp` gains
`rollCallReplyPlan()` and is linked by every image). These are the current `.hex`.

**OQ#10 — log file naming / rotation + tail recovery (resolved).** Captures are
named `<id>_<index>.BIN` with a monotonic, EEPROM-persisted index and are opened
`O_CREAT|O_EXCL` after probing past any existing index (`core/log_naming.h`,
host-tested by `test_log_naming`), so a wrap or an EEPROM reset can **never**
overwrite an older capture (the previous `ADRLOG%02u` + `O_TRUNC` scheme could).
`LogWriter::finish()` now calls `sink.truncate()` after the footer so a cleanly
closed capture ends exactly at the footer with no pre-allocated padding; a power
loss skips `finish()`, and `tools/adr2csv.py` recovers that file by stopping at
the unwritten tail and salvaging the intact records (`test_roundtrip.py` case 5).
Recovery assumes a **freshly formatted card** (unwritten extent reads as zeros);
on a reused card stale tail data stops recovery at the first non-record byte —
format the card before each drop (`docs/hardware-day.md`). SdFat-side truncate on
real hardware is **not hardware-run**: `FsFile::truncate()` is source-confirmed to
set the file size to the write position, but has not been exercised on a card.

**OQ#12 — timebase RTC-anchor honesty (partial; the host-doable slice resolved).**
The disciplined estimator + state machine (`core/timebase.h`) was already built
and host-tested; the open part is the *driver plumbing* that feeds it. One honesty
defect in that plumbing is now fixed. The boot path on both boards used to call
`g_time.onRtc(tick, 0.0)` unconditionally — a fabricated absolute time with no
real DS3231 read (that driver is unwritten, Rule 11). `Timebase::onRtc()` adopts
the RTC error bound `config::kRtcErrorS` (±1 s), so a node with no GNSS and no
beacon would stamp its capture header with `est_time_error_us = 1,000,000` —
advertising RTC-grade time quality for a meaningless 1970 epoch, when the honest
pre-anchor bound is the "unknown" sentinel (1e9 s). The anchor is now gated:
`adis::anchorFromRtc()` (`core/time_anchor.h`) feeds `onRtc()` **only** when
`hal::IRtc::readUtc()` returns a valid reading; until the DS3231 driver exists,
`adis::NullRtc` fails the read, so the timebase keeps its honest "unknown" bound
and the header truthfully reports undisciplined time. Host-tested by
`test_time_anchor` (a `NullRtc` must leave the error "unknown", a valid fake RTC
adopts exactly `kRtcErrorS`). **Still open (hardware / datasheet-gated):** the
PPS-edge capture ISR and the GNSS UTC-of-second it needs; how the DS3231 is set
and read (its driver); whether the node should periodically re-read the RTC in
UNLOCKED (today's anchor is boot-only); and confirming the fixed radio-latency
constant `kBeaconRadioLatencyS` (airtime only — the TX/RX processing delay is not
yet folded in). The beacon feed itself (`onBeacon`, node `Sync` handler) is wired
and carries the master's f64 UTC.

**Roll-call identity honesty (resolved; owner decision 2026-12-12 — silent until
provisioned).** A node answers the Sync Master roll-call (0xAE ping) in a reply
time-slot derived from its SD calibration `node_id`'s index in the fixed 12-entry
roster (`config::kExpectedNodeIds`). The node code previously had a `kNodeIndex=0`
placeholder: a node with **no** `node_id` fell back to the first roster entry and
replied **as `PLT-FL`** — a false "present" for that platform corner — and a node
whose id was not in the roster was coerced into **slot 0**, colliding with
`PLT-FL`'s real slot. The decision is now `rollCallReplyPlan()`
(`core/radio_link.cpp`): a node answers **only** when its id is a recognised
roster entry; an un-provisioned (null/empty) or unrostered id makes the node stay
**silent** rather than masquerade or collide. Receive is never gated, so a silent
node still logs; the master shows it as non-answering (the honest signal to
provision `CALIB.TXT`). The `kNodeIndex` placeholder and its `nodeRollCallId()`
fallback were removed. Host-tested by `test_radio_safety`
(`test_rollcall_silent_without_node_id`, `test_rollcall_silent_for_unrostered_id`,
`test_rollcall_replies_in_assigned_slot_for_rostered_id`). Bench note: a box set
to a non-roster id (e.g. `BENCH-STRUCT`) will not answer roll-call — use a real
roster id to exercise it.

| Env | SHA-256 of `firmware.hex` |
|-----|---------------------------|
| adr_struct | `9dd4126b59a63a1d4d22d7e23c2aaccb2438bb9dfd109cf9ba1f0ff830d80a07` |
| adr_canopy | `f6586fdaeabf01e8c97e0b20544c79d2ebd87a80e7bde4388dfea4f39da05570` |
| adr_extract | `3b7d60428ab84fe0de5fd9b9d440be14c3c1e94ca2da24646edab94a07a52ce7` |
| adr_tension | `43176cca4342893e3085a02290c507a7b43b871b1e58fa373cc68abfd26ce130` |
| syncmaster | `98dc9fbe568266d8a337c7636411d5e5b38322812962f405ab1fb431816750d6` |

---

## 4. The complete UNVERIFIED list — and the exact bench check that closes each

Everything below is believed correct from the datasheet / library source / KiCad
list but has **never been observed on hardware**. Each line names the one check
that would retire it.

1. **LoRa control packet layout** (`core/control_packet.h`, 14 bytes: magic
   `0xAD`, command, u16 seq, f64 epoch, CRC-16/CCITT-FALSE). **RESOLVED (V9):**
   the reference `SyncMaster.ino` is restored and the wire bytes are reconciled
   **byte-for-byte** on both ends (5-vector diff identical; `test_golden_vectors`
   is the fixture). The reference is committed frozen in `reference/firmware/`.
   Remaining UNVERIFIED only in that no real RFM95W has sent/received a frame.
2. **LoRa radio parameters** (`config.h`: 919.9 MHz, 500 kHz BW, **20 dBm** (V9
   owner decision, matching the reference; needs the RFM95W PA_BOOST/PaDac path),
   2.0 dBi / 0.5 dB placeholders, 1 % duty, 1000 ms beacon). **Closes when:** band
   edges, power, antenna gain and any duty limit are confirmed against the current
   ACMA LIPD determination and any Defence frequency clearance, and link range is
   measured on the bench at 500 kHz.
3. **RFM95W driver** (`drivers/rfm95_radio`) is a stub — no SX127x register init.
   **Closes when:** the register init is written against the SX127x datasheet and
   a packet is sent and received between two real radios.
4. **ADS1220 register values** (Reg0 `0x0E`, Reg1 `0xD4`, Reg2 `0x40`, Reg3
   `0x00`). **Closes when:** `begin()`'s read-back-and-compare succeeds against a
   real ADS1220 and a known bridge load reads the expected counts→kN.
5. **Per-channel ADS1220 internal-oscillator rate** (Rev B — no shared clock).
   Each ADS1220 free-runs on its internal oscillator (~±2 %); the firmware records
   each channel's **measured** rate in the header (`channel_rate_hz`) and
   `adr2csv.py` resamples onto one grid. **Closes when:** pin 33 (`ADC_CLK_T`) is
   confirmed **undriven** on hardware, each channel's measured rate is read back
   and is within tolerance of 2000 SPS, and the five rates are seen to differ as
   expected. *(The optional shared-clock path `-D ADIS_ADS1220_SHARED_CLOCK` (pin
   33 FlexPWM) stays isolated and inert — it applies only to a future breakout that
   exposes CLK, and the datasheet question "does the ADS1220 need a register bit to
   accept an external clock?" remains unanswered; no invented register, Rule 11.)*
6. **ADS1220 RESET→WREG 500 µs delay**. **Closes when:** confirmed against the
   datasheet timing and/or scoped on hardware.
7. **Per-channel DRDY-driven sampling + per-channel timestamps** (Rev B): each of
   the five TENSION channels has its own DRDY line (15/23/24/25/28) and is
   timestamped on its own edge; there is no shared edge and no cross-check (both
   removed with the shared clock). **Closes when:** measured on hardware with all
   five DRDY lines attached, each channel's edge-to-timestamp path exercised, the
   ≥50 %-period read budget confirmed, and `adr2csv.py` shown to resample the
   per-channel streams onto one grid (host side: `test_channel_rate`).
8. **Sampling-interrupt NVIC priority is not set** (design gap; both schedulers
   at default 128). **Closes when:** a priority is chosen and bench-validated for
   worst-case ISR-entry jitter (`IntervalTimer::priority()` for the timer path;
   the GPIO/DRDY path needs the vendor IRQ mapping confirmed).
9. **µs-counter wrap PRIMASK critical section** (`app/teensy_clock.h`). The maths
   is host-tested across the 2³² µs (~71.6 min) wrap, but the PRIMASK
   save/restore is not bench-run. **Closes when:** run across a real wrap on a
   Teensy.
10. **Timebase adopt serialisation.** Only one context may `adoptModel()` at a
    time. **Closes when:** the on-target PPS-edge driver is written to serialise
    its adopt against the main-loop beacon adopt (a brief interrupt mask) and
    confirmed on hardware.
11. **Beacon latency models airtime only** (`kBeaconRadioLatencyS =
    kLoraAirtimeS`). The radio's fixed TX/RX processing delay is not included.
    **Closes when:** that delay is measured on the bench and folded into the
    constant.
12. **Node watchdog** (`app/node_watchdog`) programs WDOG1 from the framework
    register map but has not run on hardware. **Closes when:** a real stall is
    induced on a Teensy and the WDOG1 reset fires in the configured window,
    yielding a fresh non-overlapping file.
13. **EEPROM persistence** of the re-arm flag and the transmit inhibit. **Closes
    when:** a real board is power-cycled / watchdog-reset and both flags are read
    back as persisted (record magic `ADR2`).
14. **Battery ADC** (`drivers/battery_adc`) uses `analogRead` with a documented
    2:1 divider, no register-level ADC setup. **Closes when:** known battery
    voltages are applied and the reported voltage/scale is checked on hardware.
15. **SD write-latency record (type 4)** — format/CRC host-tested, but the latency
    *values* are only meaningful on a real card. **Closes when:** the bench
    acquisition soak (`docs/bench-procedure.md`) histograms real latencies.
16. **Pin map measured on a board.** `board_pins.h` is reconciled to the KiCad
    CSVs on paper and gated by `test_pins.py`. **Closes when:** each net is
    continuity-checked on the physical carrier and Sync Master.
17. **≤1 s loss bound on power-cut** (the 1 Hz `flush()`). The host test proves a
    footer-less file is still readable but cannot re-measure the 1 s bound (no
    wall clock). **Closes when:** a real power-cut during logging is timed.
18. **`kNodeIndex`** in `main.cpp` is a `0` placeholder. **Closes when:** the
    per-unit id/index comes from the SD calibration file (open question #9).
19. **Trigger noise immunity (fire-on-first, added V9).** The trigger now fires on
    the first over-threshold sample (reference behaviour; no 2-sample deglitch), so
    a single glitch sample ≥ the threshold will start a capture. Host-tested for
    correctness, but real-sensor noise behaviour is unknown. **Closes when:** a
    bench run with live sensors shows no spurious triggers; if it is a problem,
    reconsider a short confirmation window (noting it would delay t0).

---

## 5. Assumptions the user should confirm

These are design choices currently taken on faith; none is tested because the
authority for each lives outside this repo.

- **The 14-byte control-packet shape is correct.** No longer an assumption: it is
  reconciled **byte-for-byte** against the restored `SyncMaster.ino` (V9), which is
  committed in `reference/firmware/`. If the sketch is ever revised, both ends
  change together (Rule 10).
- **The KiCad CSVs are the current wiring.** The whole pin layer trusts
  `hardware/*.csv`; if the boards were re-spun, the CSVs (and then `board_pins.h`)
  must be refreshed.
- **`vz` negative for descent** matches the NEO-M9N UBX `velD` sign convention
  (open question #4) — unconfirmed against the module.
- **Roll/pitch/yaw and `vz` are derived on the host converter, not fused on the
  node** (open question #5).
- **ADS1220 load-link settings** (SPI mode 1, turbo, 2000 SPS, PGA 128,
  ratiometric REF on REFP0/REFN0, bridge on AIN0/AIN1) match the physical bridge
  wiring.
- **The DropLab CSV schema** (`node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,
  yaw_deg,alt_m,vz_mps,tension_kN`) is what the analyser still expects; verified
  against the *documented* schema only, as the analyser HTML is not in this
  checkout.

---

## 6. Open questions for the user

1. **Reference sketches — RESTORED.** The KiCad lists and the reference sketches
   (`ADR_Firmware.ino`, `SyncMaster.ino`, `config.h`, `RingBuffer.h`) are now in
   the repo (`reference/firmware/`); the control-packet layout and the pre/post
   windows have been reconciled against them (V9). Nothing outstanding here.
2. **ACMA / Defence clearance** for the 915–928 MHz link: confirm frequency,
   power, antenna gain and any duty limit before anyone transmits.
3. **node_id strings and the SD calibration file format** (open question #9):
   what are the exact per-unit ids and the calibration-file schema?
4. **Log file naming / rotation and tail recovery** after power loss on impact
   (open question #10).
5. **Pre/post-trigger durations** — RESOLVED (V9): set to the reference 3.0 s /
   12.0 s. Confirm the drop test is happy with the 3.0 s pre-window's RAM cost.
6. **Does the V1–V8 mapping match your eight validation prompts?** V1–V3 (the
   early rounds) are reconstructed from the commit history; if a validation
   prompt mapped to a different round, tell me which and I will re-split.

---

## 7. Bottom line

The firmware builds for every role with zero warnings, passes 149 host unit tests
across 23 suites plus five host integration/round-trip/end-to-end/pin/self-test
checks, and the test suite has been shown (by mutation testing) to actually catch
the kinds of mistakes these subsystems could contain. Every defect found in the
verification rounds has been fixed with a test that fails without the fix.

**None of this has run on the hardware.** It has been verified against the design
on a computer. The next step is the bench (`docs/hardware-day.md`), and the
UNVERIFIED list in §4 is the gate between here and anything resembling flight.
