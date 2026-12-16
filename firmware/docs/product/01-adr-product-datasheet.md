# ADIS ADR — Product Datasheet (preliminary)

**ADIS Airdrop Data Recorder (ADR) node + Sync Master console**
Rugged, GNSS‑time‑synchronised, multi‑node load & motion recorder for airdrop and
aerial‑delivery test & evaluation.

> **Status — read first.** This is a **preliminary engineering datasheet**. The
> firmware and the board design have been **verified against the design on a
> computer** (149 host unit tests across 23 suites, all five role images build
> warning‑free, byte‑exact log round‑trip, pin map cross‑checked against the KiCad
> connection lists). **The system has NOT been run on the target hardware.** No
> figure marked *UNVERIFIED* has been measured on a physical board, and nothing
> here should be read as qualified, cleared, or ready for flight. Performance
> figures labelled *(simulated)* or *(host‑measured)* come from the host model and
> test bench, not from hardware. Document version tracks the firmware commit on
> branch `claude/adr-firmware`.

---

## 1. Overview

The ADIS ADR instruments an airdrop event. Several **recorder nodes** are placed
around a load platform, canopy and rigging; each samples motion and load through
the drop, stamps every sample onto a common UTC timebase, and writes a compact
binary log to a microSD card. A separate **Sync Master** console arms, triggers,
time‑syncs and polls the nodes over a short 915 MHz LoRa **control** link — the
radio carries command and housekeeping only; **sensor data never goes over the
air** and is recovered from the cards after the drop. A host tool converts each
log to the DropLab CSV schema for analysis.

The product line is **one hardware carrier** serving several **roles**, each a
distinct firmware image selected at build time:

| Role | Rate | Sensors logged | Typical placement |
|------|------|----------------|-------------------|
| **STRUCT** | 500 Hz | high‑g, IMU, baro | platform / load structure |
| **CANOPY** | 2000 Hz | high‑g, IMU, baro, 1 load link | main canopy riser |
| **EXTRACT** | 2000 Hz | high‑g, IMU, baro, 1 load link | extraction parachute |
| **TENSION** | 2000 Hz | up to **5** load links (one box) | sling legs / apex |
| **Sync Master** | — | none (console) | operator / airboss |

One firmware image per role; the per‑unit identity and load‑cell calibration live
in a text file on the node's own SD card, so one image serves every unit of a
role.

---

## 2. System architecture

```
   [ADR node] ─┐                                   sensor data: SD card only
   [ADR node] ─┤   915 MHz LoRa control link        (never transmitted)
   [ADR node] ─┼───────────  arm / trigger / sync / ping ───────────┐
      ...      │                                                     │
   [ADR node] ─┘                                              [ Sync Master ]
                                                              1 Hz UTC beacon,
                                                              roll‑call, console
```

- **Synchronisation.** Every node disciplines a UTC‑seconds timebase in priority
  order **GNSS 1PPS > Sync Master beacon > DS3231 RTC**. Each file header records
  the time source and the estimated error; a *TimeState* record is written
  whenever either changes.
- **Arming & triggering.** The Sync Master broadcasts arm / trigger / disarm /
  sync / ping. Nodes also self‑trigger on their own sensors. On any trigger the
  node keeps a **3.0 s pre‑trigger** history window and continues for **12.0 s**
  after.
- **Roll‑call.** The Sync Master pings; each provisioned node answers in its own
  time slot with identity + health (state, battery, time source, estimated error,
  overrun count). Arming is **refused on a partial roll‑call** unless the operator
  logs an override, so a silent node is never mistaken for an armed one.

---

## 3. Compute & platform

| Item | Specification |
|------|---------------|
| Processor board | PJRC **Teensy 4.1** — NXP i.MX RT1062, Arm Cortex‑M7 @ 600 MHz |
| Flash / RAM (MCU board) | 8 MB flash, ~1 MB RAM (two 512 KiB banks) |
| Firmware footprint | ~150–153 KB flash used (~2 % of 8 MB); acquisition buffers in RAM2 |
| Mass storage | microSD via native **SDIO** (FIFO mode) |
| Sampling clock | hardware `IntervalTimer` (STRUCT) / **per‑channel** ADS1220 **DRDY** edge (force & TENSION nodes; independent internal oscillators) — never `loop()`/`delay()` |
| Firmware model | fixed ring buffer drained to SD by a lower‑priority task; overruns counted and written to the file |

**Acquisition memory (per 2000 Hz node):** ring buffer sized to 0.25 s of
drain‑slack + a rolling 3.0 s pre‑trigger history window, both placed in RAM2.
Every 2000 Hz role now uses a **56‑byte sample frame** — the motion nodes, and in
Rev B the TENSION node too, whose per‑channel edge offsets grew its frame from 32
to 56 bytes — so all three (canopy / extract / tension) leave **~28 % of RAM2 free**
(147,744 B); the 500 Hz STRUCT role leaves **~80 %** (420,768 B).

---

## 4. Sensor suite

Exact part numbers, official datasheets and register detail are in the companion
**Component Datasheet Pack** (`02-component-datasheet-pack.md`).

| Function | Device | Interface | Notes |
|----------|--------|-----------|-------|
| High‑g acceleration | ADXL375 (±200 g) | SPI | shock/impact channel |
| 6‑axis IMU (accel+gyro) | ISM330DHCX | SPI | attitude inputs (fused host‑side) |
| Barometric altitude | BMP390 | I²C | altitude / descent rate inputs |
| GNSS + 1PPS | u‑blox NEO‑M9N | UART + PPS | position + primary time reference |
| Load link (strain gauge) | TI ADS1220 ×≤5 | SPI | 24‑bit, 2 kSPS, PGA 128, ratiometric bridge |
| Real‑time clock | DS3231 (TCXO) | I²C | timebase fallback only |
| Status | LED | GPIO | see `docs/led-patterns.md` |

**Load channels (Rev B — independent per‑channel clocking).** A TENSION box carries
up to five ADS1220 load links on the **Olimex BB‑ADS1220** breakout, whose CLK pin
is tied to ground, so **each ADS1220 free‑runs on its own internal oscillator**
(~±2 %) — there is no shared clock. Each channel has its **own DRDY interrupt**
(pins 15/23/24/25/28) and is **timestamped on its own edge**; the node writes one
per‑channel load record (with that channel's absolute timestamp) and records each
channel's **measured sample rate** in the file header. The host converter
(`adr2csv.py`) groups the channels and **resamples them onto one uniform time grid**,
reporting the per‑channel rates and the grid used. Counts convert to **kN** per the
SD calibration file: `kN = (raw − zero) × scale`.

**Signal convention (output CSV):** `vz` is negative for descent; `tension_kN` is
blank for non‑load nodes; attitude and vertical velocity are derived **host‑side**
to keep the real‑time path lean.

---

## 5. Timebase (Rule 6)

| Parameter | Value |
|-----------|-------|
| Representation | UTC seconds as `double`, common to all nodes |
| Discipline priority | GNSS 1PPS → Sync Master beacon → DS3231 free‑run |
| Locked error, GNSS (simulated) | ~8 µs (≪ 100 µs target) |
| Two nodes to one beacon (simulated) | agree to ~1.0 µs |
| Holdover | growing, honestly‑reported error bound after PPS loss |
| Undisciplined | reports error as **"unknown"** (not a false RTC‑grade bound) |
| Recorded per file | time source + estimated error (header + TimeState records) |

> *UNVERIFIED:* the PPS‑edge capture driver, how the DS3231 is set, and the fixed
> beacon radio‑latency constant are hardware/bench items; the figures above are
> from the host timebase model.

---

## 6. Trigger & capture

| Parameter | Value |
|-----------|-------|
| Trigger sources | resultant g, load (kN), radio command, manual mark |
| Default g threshold | 2.5 g resultant (per‑role build‑time) |
| Default load threshold | 5.0 kN (per‑role build‑time) |
| Pre‑trigger window | 3.0 s of history retained |
| Post‑trigger window | 12.0 s |
| Re‑trigger debounce | 50 ms |
| Overrun handling | counted and written to the file footer (never silently dropped) |
| Card‑full / write fail | latched; capture stops cleanly (footer written, file closed, fault raised) |

Thresholds and windows are **per‑role build‑time** values in `config.h`; they are
not SD‑settable. Per‑unit calibration is the only thing the SD file changes.

---

## 7. Radio control link

| Parameter | Value |
|-----------|-------|
| Module | HopeRF RFM95W (Semtech SX1276), 915–928 MHz |
| Operating channel | 919.9 MHz fixed |
| Modulation | LoRa, BW 500 kHz, SF7, CR 4/5, explicit header, CRC on |
| TX power (config) | +20 dBm |
| Beacon | 1 Hz UTC sync beacon |
| Control packet | 14 bytes — arm / trigger / sync / ping / disarm; magic `0xAD`; CRC‑16/CCITT‑FALSE |
| Node reply | 22 bytes (`0xAE`) — identity + health; roll‑call up to 12 nodes in 100 ms slots |
| Time‑on‑air (host‑computed) | 11.58 ms (14‑byte command), 14.14 ms (22‑byte reply) at BW500 |
| Spectrum (host‑computed) | EIRP 21.5 dBm (141 mW); PSD 0.847 mW/3 kHz; occupied 919.65–920.15 MHz |
| Safety | node transmitter **inhibited by default** (lifts only on a valid master command); receive never gated; a node answers roll‑call only with a recognised roster identity, else stays silent |

> *UNVERIFIED / UNCONFIRMED:* the RFM95W SX127x register init is not yet written
> (driver stub); TX/RX processing latency is not folded into the beacon latency
> constant; and the LoRa channel/power/duty must be confirmed against the **ACMA
> LIPD class licence** (915–928 MHz) and any Defence spectrum clearance before
> transmitting. Computed EIRP/PSD sit well under the ACMA digital‑modulation
> limits (1 W EIRP, 25 mW/3 kHz) but are not measured.

---

## 8. Data logging & output

| Item | Specification |
|------|---------------|
| Medium | microSD (SDIO), file pre‑allocated on arm |
| File format | binary v1 — 512‑byte header, fixed sample/trigger/time‑state/write‑latency records, 48‑byte footer |
| Integrity | CRC‑32 over the record area; footer magic; overrun + fault counts in the footer |
| Sample size | 56 bytes (motion roles) / 32 bytes (tension) |
| Capture naming | `<id>_<index>.BIN`, monotonic non‑reusing index, `O_CREAT|O_EXCL` — never overwrites an older capture |
| Power‑loss recovery | a capture interrupted by power loss is recovered by the host converter (intact records salvaged) |
| Calibration provenance | per‑channel zero/scale and a calibrated/uncalibrated flag written into every header |
| Host converter | `tools/adr2csv.py` → DropLab CSV; `tools/adr_report.py` bench report |
| CSV schema | `node_id, t_s, ax_g, ay_g, az_g, roll_deg, pitch_deg, yaw_deg, alt_m, vz_mps, tension_kN` |

---

## 9. Power & mechanical

| Item | Specification |
|------|---------------|
| Node power | 1S2P 18650 Li‑ion; 5 V `POWER_IN` rail; on‑board sense via 2:1 divider |
| Low‑battery behaviour | logging stops cleanly below 3.3 V |
| Node external I/O | load‑link connector (bridge), wired‑trigger input, power in, tension expansion (channels 2–5) |
| Sync Master I/O | OLED display, arm + trigger buttons, panel LED, open‑drain wired‑trigger **output**, GNSS, power in |
| Enclosure | *TBD — ruggedised/sealed; see Production & Cost document* |
| Environmental | *not yet qualified — see Documentation Requirements (MIL‑STD‑810 etc.)* |

---

## 10. Calibration & configuration

- **Per‑unit** values live in `CALIB.TXT` on each card (node identity + per‑channel
  load‑cell zero and scale). Format spec: `docs/calibration-file.md`.
- **Per‑role** build‑time tunables (rates, thresholds, windows, radio) are fixed in
  the firmware image for that role.
- **Roll‑call identity** is the node's calibration `node_id`, matched against the
  fixed 12‑entry roster; an un‑provisioned node stays silent rather than answer
  under a wrong identity.

---

## 11. Firmware & verification status

| Aspect | State |
|--------|-------|
| Host unit tests | **149 / 149** pass across 23 suites |
| Build | all five role images build at `-Wall -Wextra` with **0 warnings** |
| Log round‑trip | byte‑exact values, microsecond‑exact time; power‑loss recovery tested |
| Pin map | cross‑checked against the KiCad connection lists by an automated gate |
| Hardware | **not run on any physical board** |
| Qualification | **none** — not environmentally tested, not EMC tested, not flight‑cleared |

The consolidated verification record, the complete UNVERIFIED list with the bench
check that closes each item, and the first‑power‑up procedure are in
`docs/verification-report.md` and `docs/hardware-day.md`.

---

## 12. Variants & ordering (indicative)

| Variant | Firmware env | Load channels | Primary use |
|---------|--------------|---------------|-------------|
| ADR‑STRUCT | `adr_struct` | 0 | 500 Hz structural / platform |
| ADR‑CANOPY | `adr_canopy` | 1 | 2 kHz main canopy |
| ADR‑EXTRACT | `adr_extract` | 1 | 2 kHz extraction chute |
| ADR‑TENSION | `adr_tension` | up to 5 | 2 kHz multi‑sling tension box |
| ADR‑SYNC | `syncmaster` | — | operator console |

Build cost at prototype / small‑batch / production volumes, production options, and
the required documentation package are in the companion documents in this folder.

---
*Preliminary — verified in software, not on hardware. Not for flight use.*
