# ADIS ADR firmware — verification report

**Status: verified against the design on a computer. It has NOT run on the
hardware.** Nothing in this document should be read as qualifying, clearing or
approving the firmware for flight. Every result below was produced by building
and running host code in a cloud container; no Teensy, no sensor, no radio and
no SD card were in the loop. The purpose of this report is to say exactly what
*was* checked, what *was not*, and what has to happen on the bench before any of
it can be trusted.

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
engine (G/kN/radio/manual with consecutive-sample debounce); the SD calibration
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
`test_channel_sync`, `test_radio_logging` pass; the radio-during-logging suite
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
Computed: EIRP 15.5 dBm (35.5 mW) ≪ 1 W, PSD 0.213 mW/3 kHz ≪ 25 mW/3 kHz,
occupied 919.65–920.15 MHz inside 915–928; arm/trigger/disarm reach all 11 nodes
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
   *Fix:* clamp both counters to bounded ranges (satellites 0..99, source 0..9)
   before formatting — a no-op for every real value, and it lets the compiler
   prove no truncation. Added `test_display_satellite_count_is_bounded`
   (fails without the clamp, passes with it). All seven images now build clean at
   `-Wall -Wextra`.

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
| adr_struct (500 Hz) | 148,476 B | 350,240 B | 75,520 B | 448,768 B (85.6 %) |
| adr_canopy (2000 Hz) | 148,476 B | 350,240 B | 264,544 B | 259,744 B (49.5 %) |
| adr_extract (2000 Hz) | 148,476 B | 350,240 B | 264,544 B | 259,744 B (49.5 %) |
| adr_tension (2000 Hz) | 151,548 B | 350,176 B | 156,512 B | 367,776 B (70.1 %) |
| syncmaster | 91,132 B | 408,928 B | 12,416 B | 511,872 B (97.6 %) |
| adr_struct_fake | 148,476 B | 350,240 B | 75,520 B | 448,768 B (85.6 %) |
| adr_tension_fake | 148,476 B | 350,176 B | 156,512 B | 367,776 B (70.1 %) |

Flash is ~2 % of the 8 MB part on every image. RAM2 holds the acquisition
buffers (`DMAMEM`); the worst case (canopy/extract) still leaves 49.5 % of RAM2
free. **"RAM1 free (stack)" is the teensy_size "free for local variables"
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

### Firmware binary SHA-256 (built from commit `507fd57`)
The flashable `firmware.hex` is the authoritative artefact. It is **reproducible**
— rebuilding from a clone at a *different path* produced identical `.hex` hashes
for the two envs re-tested (`adr_struct`, `syncmaster`). The `.elf` embeds
absolute debug paths and is therefore **build-specific** (its hash changes with
the build directory); it is listed for completeness only.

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

---

## 4. The complete UNVERIFIED list — and the exact bench check that closes each

Everything below is believed correct from the datasheet / library source / KiCad
list but has **never been observed on hardware**. Each line names the one check
that would retire it.

1. **LoRa control packet layout** (`core/control_packet.h`, 14 bytes: magic
   `0xAD`, command, u16 seq, f64 epoch, CRC-16/CCITT-FALSE). *Reconstruction
   (Rule 10).* **Closes when:** the lost `SyncMaster.ino` is restored and the
   wire bytes are reconciled byte-for-byte on both ends (the golden vectors are
   the fixture to diff against).
2. **LoRa radio parameters** (`config.h`: 919.9 MHz, 500 kHz BW, 14 dBm, 2.0 dBi
   / 0.5 dB placeholders, 1 % duty, 1000 ms beacon). **Closes when:** band edges,
   power, antenna gain and any duty limit are confirmed against the current ACMA
   LIPD determination and any Defence frequency clearance, and link range is
   measured on the bench at 500 kHz.
3. **RFM95W driver** (`drivers/rfm95_radio`) is a stub — no SX127x register init.
   **Closes when:** the register init is written against the SX127x datasheet and
   a packet is sent and received between two real radios.
4. **ADS1220 register values** (Reg0 `0x0E`, Reg1 `0xD4`, Reg2 `0x40`, Reg3
   `0x00`). **Closes when:** `begin()`'s read-back-and-compare succeeds against a
   real ADS1220 and a known bridge load reads the expected counts→kN.
5. **ADS1220 external common clock** (pin 33 FlexPWM, target ~4.096 MHz).
   **Closes when:** pin 33 is scoped for the achieved frequency, the resulting
   sample rate is read back, CLK-pin availability on the Olimex BB-ADS1220 is
   confirmed, and the datasheet question "does the ADS1220 need a register bit to
   accept an external clock?" is answered. *(The clock-source step is isolated
   and inert until then — no invented register, Rule 11.)*
6. **ADS1220 RESET→WREG 500 µs delay**. **Closes when:** confirmed against the
   datasheet timing and/or scoped on hardware.
7. **Force-node DRDY-driven sampling + 5-channel data-ready cross-check**
   (`core/channel_sync.h`): DRDY interrupt attach, START/SYNC skew, and the
   ≥50 %-period read budget. **Closes when:** measured on hardware with the DRDY
   lines attached and the per-second cross-check exercised with a real
   out-of-step channel.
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

---

## 5. Assumptions the user should confirm

These are design choices currently taken on faith; none is tested because the
authority for each lives outside this repo.

- **The 14-byte control-packet shape is correct.** It is a reconstruction of the
  lost `SyncMaster.ino`. If the real sketch differs, both ends change together
  (Rule 10).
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

1. **Reference sketches.** The KiCad lists are restored; the lost `ADR_Firmware/`
   and `SyncMaster/` sketches are not. They are needed to freeze the
   control-packet layout (and confirm pre/post-trigger windows) — can they be
   provided?
2. **ACMA / Defence clearance** for the 915–928 MHz link: confirm frequency,
   power, antenna gain and any duty limit before anyone transmits.
3. **node_id strings and the SD calibration file format** (open question #9):
   what are the exact per-unit ids and the calibration-file schema?
4. **Log file naming / rotation and tail recovery** after power loss on impact
   (open question #10).
5. **Pre/post-trigger durations** — is `PRETRIGGER_S = 2.0 s` and the post-trigger
   window what the drop test needs (open question #8)?
6. **Does the V1–V8 mapping match your eight validation prompts?** V1–V3 (the
   early rounds) are reconstructed from the commit history; if a validation
   prompt mapped to a different round, tell me which and I will re-split.

---

## 7. Bottom line

The firmware builds for every role with zero warnings, passes 130 host unit tests
across 21 suites plus five host integration/round-trip/end-to-end/pin/self-test
checks, and the test suite has been shown (by mutation testing) to actually catch
the kinds of mistakes these subsystems could contain. Every defect found in the
verification rounds has been fixed with a test that fails without the fix.

**None of this has run on the hardware.** It has been verified against the design
on a computer. The next step is the bench (`docs/hardware-day.md`), and the
UNVERIFIED list in §4 is the gate between here and anything resembling flight.
