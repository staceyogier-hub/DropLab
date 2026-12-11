# Reference firmware — provenance & reconciliation

These five files are the **restored original reference** for the ADIS ADR, re-provided by the
project owner on 2026-12-11 after the earlier copy was lost with a previous container. They are the
**Rule 10 / Rule 5 authority** for the shared contract and are kept here **frozen** — do not edit
them to match the firmware; the firmware is reconciled to them.

| File | What it is authority for |
|------|--------------------------|
| `SyncMaster.ino`   | the shared sync/control packet layout (Rule 10) and the Sync Master behaviour |
| `ADR_Firmware.ino` | the node state machine, CSV row contract, trigger logic, vz/attitude intent |
| `config.h`         | build-time tunables, role enum, pin map, trigger/timing constants |
| `RingBuffer.h`     | the pre-trigger ring semantics |
| `README.md`        | the mission description and completion notes |

`config.h` carries `ADR_FW_VERSION "0.9.2"` with an internal note dated **11 Dec 26** ("pin map
aligned to the KiCad ADR carrier"), so this reference is **current**, not an old draft.

> **Important: the reference is a scaffold, not working flight code.** `ADR_Firmware.ino`'s sensor
> shims — `readImu()`, `readGnss()`, `readHighG()`, `readBaro()`, `readLoadLink()` — are `TODO`
> stubs that return zeros / `false`. The reference therefore defines the **contract** (packet, CSV
> schema, state machine, pin map, trigger rule, timing constants) and the **on-node processing
> intent**, but its sensor/driver layer is as unimplemented as this repo's. "Divergence" below means
> a deliberate design choice in this firmware, not a defect in either.

The uploaded KiCad connection lists were diffed against `hardware/ADR_carrier_connections.csv` and
`hardware/SyncMaster_connections.csv` in the repo and are **identical**.

---

## A. Confirmed matches (firmware already agrees — no action)

1. **Control packet, byte-for-byte.** `src/core/control_packet.cpp` `encode()` was diffed against
   `SyncMaster.ino` `broadcast()` across five command vectors (A/T/S/P/D): **identical**. Magic
   `0xAD`; cmd byte; `u16` seq little-endian; `f64` epoch via `memcpy` (LE); `crc16` (CCITT-FALSE,
   init `0xFFFF`, poly `0x1021`) over bytes 0–11, LE, at bytes 12–13. 14 bytes total. **This closes
   open question #2 for the command packet.**
2. **CSV row schema**, exact: `node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN`.
3. **Node state machine** enum IDLE/CONFIG/ARMED/LOGGING/POST/OFFLOAD.
4. **vz sign convention:** descent **negative** (reference `r.vz_mps = -vDown`). **Closes OQ#4.**
5. **Pre-trigger ring semantics** (overwrite oldest, replay oldest→newest). This repo's `PreTrigger`
   matches; it additionally carries an overrun-counting SPSC ring (Rule 4) — a superset.
6. **Pin map:** `include/board_pins.h` matches `reference/firmware/config.h` pin-for-pin and the
   restored CSVs (`tools/test_pins.py` enforces it in `make test`).
7. **Role enum 0–3** STRUCT/CANOPY/EXTRACT/TENSION and **row rates** 500 / 2000 Hz.
8. **Load-cell scale:** the reference compiles `LOADCELL_KN_PER_COUNT 1.0e-5f`; this firmware instead
   takes the per-channel scale from the **SD calibration file** (`cal_scale`) per Rule 8 (per-unit,
   not compiled). Not a conflict — a stricter reading of Rule 8. The reference's value is a sane
   first-guess for the SD file.

## B. Divergences — deliberate design choices in this firmware (decisions for the owner)

| # | Item | Reference | This firmware | Risk / cost of adopting the reference |
|---|------|-----------|---------------|----------------------------------------|
| D1 | Pre-trigger window | `PRETRIGGER_S 3.0` | `kPretriggerSeconds 2.0` | RAM2: CANOPY/EXTRACT free drops 49.5% → **~28.2%**, just under the 30% guideline (≈147 KB still free). STRUCT/TENSION fine. |
| D2 | Post-trigger window | `POSTTRIGGER_S 12.0` | `kPostTriggerSeconds 10.0` | **Free** — post-trigger is streamed to SD, no RAM cost. |
| D3 | G trigger default | `TRIG_G_THRESHOLD 2.5` | `kTrigGThresholdDefault 3.0` → **adopted 2.5** | Resolved 2026-12-11: set to the reference 2.5 g. A compiled **per-role** default in `config.h`; **not** in the per-unit SD file. |
| D4 | kN trigger default | `TRIG_KN_THRESHOLD 5.0` | `kTrigKnThresholdDefault 0.0` → **adopted 5.0** | Resolved 2026-12-11: set to the reference 5.0 kN. Per-role `config.h` default; **not** SD-settable (`CALIB.TXT` holds node_id + load zero/scale only — see `docs/calibration-file.md`). |
| D5 | Trigger debounce | `TRIG_DEBOUNCE_MS 50` (time) | `kTriggerDebounceSamples 2` (samples) | Mechanism change. 50 ms = 100 samples @2 kHz / 25 @500 Hz vs 2 samples now — reference is far less twitchy. Real behaviour change. |
| D6 | vz computed | **on-node** (GNSS −vDown, baro complementary fallback) | **on-host** converter | Architectural (OQ#5). Reference's GNSS feed is itself a `TODO`; attitude is a zero-stub in both. |
| D7 | RF band/power/BW | `915.0 MHz`, `20 dBm`, default BW (125 kHz) | `919.9 MHz`, `14 dBm`, `500 kHz` | See note below — not a simple adopt. |
| D8 | CAMSYNC role (4) | defined, "Not implemented" | absent | Documentation only unless the imaging line is in scope. |
| D9 | node_id naming | `PLT-FL/FR/RL/RR`, `LOAD-FL/../LOAD-CT`, `CANOPY`, `EXTRACT` (+ sling legs) | placeholder `ADR-01..11` | Low — rename the roll-call placeholders to the reference scheme (OQ#9). The 11-node roll-call set itself is this firmware's own (the reference has no roll-call — see D10). |
| D10 | Node→master transmit | **none** (reference node never transmits; Sync Master is TX-only) | node replies `0xAE` for roll-call; Sync Master has an RX path | This firmware's addition (OQ#7). Kept per owner's "keep both". Documented as an extension, not a reference match. |

**D7 (RF) note — the reference is not directly adoptable.** `915.0 MHz` as a literal centre sits on
the very bottom edge of the AU 915–928 band; at any real bandwidth the occupied channel spills
**below 915 MHz, outside the band**. This firmware's `919.9 MHz` is a properly in-band channel. The
reference's **20 dBm** is a legitimate choice this firmware can adopt (vs its conservative 14 dBm);
`20 dBm` requires the RFM95W PA_BOOST/PaDac path in the (still-unwritten) driver and raises TX
current. Changing power/BW couples to `test_spectrum`, `docs/radio-protocol.md` and the CLAUDE.md
figures. **Held for an explicit decision** (owner was asked "which is best for the purpose").

## C. Still genuinely open after this reconciliation

- **OQ#5 attitude:** neither side fuses attitude yet (reference `readImu` returns zeros). Decide
  host-side (this firmware) vs on-node (reference intent) before a driver is written.
- **OQ#10** log file naming / rotation / tail-recovery — the reference opens one `logFile` and does
  not rotate; no new information.
- **OQ#9** final node-id strings (convention now known from the reference).

---

*This file is a working record, not a flight document. The firmware has been verified against the
design on a computer; it has not run on the hardware.*
