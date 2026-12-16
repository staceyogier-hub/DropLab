# ADIS ADR — Documentation Requirements

The document package needed to **manufacture, qualify and sustain** the ADR as a
product, with each item's purpose and its current status in this repository. The
project already carries an unusually strong head start: much of the hard technical
specification exists and is version‑controlled.

> **Status gate.** The firmware is **verified in software, not on hardware; not
> qualified, cleared or ready for flight.** The qualification and safety documents
> below cannot be *completed* until first‑silicon bring‑up (`docs/hardware-day.md`)
> closes the UNVERIFIED list — but they can and should be *drafted and baselined*
> now, so the campaign has a frame to fill in.

Status key: **Exists** (in repo, usable as‑is or near) · **Exists (HW design)**
(in the external **ADR Rev B** KiCad design‑of‑record, issued 2026‑12‑12 — held
with the hardware project, not in this firmware repo; only
`hardware/ADR_RevB_teensy_pinmap.csv` is mirrored here) · **Seeded** (repo material
is a strong starting point) · **To create**.

---

## 1. Core document package

| Document | Purpose | Status | Repo basis |
|----------|---------|--------|------------|
| **BOM & AVL** (Approved Vendor List) | Every component (ref des, MPN, approved mfrs/alternates) for build, procurement, obsolescence control | BOM Exists (HW design); AVL To create | Rev B BOM `ADR_RevB_BOM.csv` + parts list `ADR_RevB_parts.json`; add approved mfrs/alternates for the AVL |
| **Schematics** | Electrical design of record — review, debug, baseline | Exists (HW design) | Rev B KiCad schematic `ADR_RevB.kicad_sch` + exported `ADR_RevB_schematic.pdf` (SyncMaster + charge‑distribution board too) |
| **PCB fab drawing + Gerbers** | Fabricate the bare board (drill, stackup, impedance, fab notes; + IPC‑2581/ODB++) | Layout Exists (HW design); Gerbers/fab‑drawing To export | Rev B PCB layout `ADR_RevB.kicad_pcb` (DRC run: `ADR_RevB_drc.txt`); Gerber/IPC‑2581 export + a formal fab drawing remain |
| **Assembly drawing + pick‑and‑place (centroid)** | Populate, reflow, inspect (CM input; stencil/paste, assembly notes) | CPL Exists (HW design); drawing To create | Rev B placement/centroid `ADR_RevB_CPL.csv`; assembly drawing + notes to formalise |
| **Wiring / Interface Control Document (ICD)** | Connector pinouts + external interfaces (SD, battery, load‑link cabling, antenna, Sync Master link), signal levels — for integration/harness | Seeded | `include/board_pins.h` + `hardware/ADR_RevB_teensy_pinmap.csv` (+ Rev A `hardware/*.csv`, SyncMaster) + the Rev B schematic + `docs/radio-protocol.md` |
| **Acceptance Test Procedure (ATP) / FAT** | Per‑unit pass/fail functional test before delivery — quality gate | Seeded | `docs/bench-procedure.md`, `tools/adr_report.py`, the host test suite |
| **Calibration procedure + per‑unit certificate** | Zero/scale each load channel vs a traceable reference; record values, date, operator, reference standard — measurement traceability | Seeded | `docs/calibration-file.md` + `cal` console workflow |
| **Qualification / Environmental Test Plan & Report (ETP/ETR)** | Define the tailored MIL‑STD‑810 (+461 if imposed) matrix and levels; record results — proves the design survives its environment | To create (draft now) | Compliance landscape in `04-production-and-cost.md §7` |
| **Configuration Management Plan + version control** | Identify, baseline and change hardware/firmware/docs (ECO/ECN) with traceable part/rev numbers — change control + reproducibility | Exists | git + frozen `reference/` + `reference/PROVENANCE.md` |
| **Firmware release record + SBOM** | Exact firmware version/hash per image, toolchain, pinned deps, Software Bill of Materials — supply chain, vuln, reproducibility | Exists | libs pinned in `platformio.ini`; binary hashes in `docs/verification-report.md` |
| **User / operator manual** | Arm/trigger/sync; provision `CALIB.TXT`; offload + convert data; LED patterns; safe RF‑near‑aircraft operation | Seeded | `docs/led-patterns.md` + `docs/radio-protocol.md` |
| **Safety case / Li‑ion risk assessment** | Hazard analysis (thermal runaway, venting, landing impact on the pack, RF near aircraft/ordnance) + mitigations — safety approval, DG shipping, stores‑clearance input | To create | Firmware's radio‑silent‑near‑aircraft behaviour is a relevant input |
| **Maintenance / sustainment notes** | Battery replacement + cycle life, firmware update, recalibration interval, spares, repair, obsolescence monitoring, storage — in‑service support | To create | — |

---

## 2. Recommended additions

- **FMEA / reliability analysis** — failure modes and effects; informs the safety
  case and the ATP coverage.
- **ESD & handling instructions** — for a board carrying bare sensor ICs.
- **Packaging & transport pack** — the **UN 38.3 Test Summary** + **UN3481** shipping
  documentation and marks (see `04-production-and-cost.md §7`).
- **Test‑fixture documentation** — the ATE, load‑cal rig and GNSS‑sim setup, so the
  line is reproducible and auditable.
- **Declaration of Conformity (RCM / CE)** — if the device is supplied commercially
  rather than remaining Defence‑owned test equipment.

---

## 3. What the repo already gives you (the head start)

The technical specifications that are usually the slowest to write already exist and
are version‑controlled:

- **Binary log format v1** — `docs/log-format.md` (512‑byte header with per‑channel
  measured rates; sample / trigger / time‑state / write‑latency / per‑channel
  load‑sample records; 48‑byte footer, CRC‑32).
- **Calibration file format** — `docs/calibration-file.md` (authoritative
  `CALIB.TXT` spec: identity + per‑channel zero/scale, counts→kN).
- **Radio control protocol** — `docs/radio-protocol.md` (wire layout, CRC, sequence
  rules, transmit inhibit, spectrum/EIRP/PSD budget, beacon latency, roll‑call).
- **Bench / acquisition‑soak procedure** — `docs/bench-procedure.md` +
  `tools/adr_report.py` (write‑latency histogram, self‑test).
- **First‑power‑up procedure** — `docs/hardware-day.md` (safest step first, per‑role
  3.3 V current budget) — the gate that must run before qualification.
- **Verification report** — `docs/verification-report.md` (what each round checked,
  defects + fixes, the consolidated **UNVERIFIED list with the exact bench check that
  closes each item**, and firmware binary hashes).
- **Pin map cross‑check** — `include/board_pins.h` reconciled pin‑by‑pin to the
  Rev B Teensy pin map (`hardware/ADR_RevB_teensy_pinmap.csv`) by
  `tools/test_pins_revb.py`, and to the Sync Master KiCad list by
  `tools/test_pins.py`, both enforced in `make test` (plus
  `tools/test_ads1220_clock.py`, which proves the default build leaves the spare
  clock pin 33 undriven).
- **Configuration management** — git history, the frozen `reference/` sketches, and
  `reference/PROVENANCE.md` recording the reconciliation.

This means the **product‑definition and software‑provenance half of the package is
largely done** — and, with the **Rev B KiCad design‑of‑record** (schematic, PCB
layout, BOM, placement, enclosure guide) now in hand, so is most of the electrical
design. The outstanding work is the **remaining manufacturing outputs (Gerber/fab‑
drawing export, assembly drawing, AVL), the formal qualification/safety documents,
and the sustainment material** — most of which cannot be *closed* until hardware
bring‑up, but should be *drafted and baselined* now.

---

## 4. Suggested sequencing

1. **Now (host‑verified stage):** the Rev B schematic + PCB layout + BOM + placement
   already exist — **export the Gerbers / IPC‑2581 and a fab drawing**, add the AVL
   (approved mfrs/alternates) to the BOM; draft the ICD, ATP, calibration procedure
   and operator manual from the seeded repo material; draft (not complete) the ETP
   and the Li‑ion safety case; start the **DSGL / ITAR‑EAR export self‑assessment**
   (the firmware is "technology").
2. **Bring‑up (hardware‑day):** execute `docs/hardware-day.md`, close UNVERIFIED
   items, and capture the results into the verification report and the draft ATP/ETP.
3. **Small batch (25–100):** complete the PCB fab + assembly drawings for the hybrid
   board; stand up the ATE + load‑cal rig with certificate output; run tailored
   MIL‑STD‑810 + UN 38.3; confirm ACMA LIPD + any Defence frequency clearance.
4. **Production (250–1000+):** complete EMC (MIL‑STD‑461 if imposed), production ATE
   documentation, DoC/RCM if commercial, and the full CM / sustainment package.

---
*The qualification, safety and export documents turn on the final build and
procurement path; items are tagged To‑create where the repo has no basis yet, and
none of the qualification set can be completed before hardware bring‑up.*
