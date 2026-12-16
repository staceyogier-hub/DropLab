# ADIS ADR — Production Options & Cost to Produce

**Scope:** the ADR node (Teensy 4.1 carrier + sensor/radio modules + 1–5× ADS1220
load links + 2× 18650 + microSD) and the Sync Master console. Build volumes
modelled at **1 / 25–100 / 250–1000+**.

> **Gate zero — read before any number below.** The firmware is **verified in
> software, not on hardware; it is not qualified, cleared or ready for flight.**
> No volume commitment is actionable until first‑silicon bring‑up
> (`docs/hardware-day.md`) closes the UNVERIFIED list in
> `docs/verification-report.md`. Every cost and compliance line here is therefore
> **conditional on that bring‑up**.
>
> **All prices are ESTIMATES** pulled from distributor listings on **2026‑12‑12**;
> they exclude reeling fees, MOQ, shipping, tariffs, currency moves and tax, and
> snippet data can be stale. **No price, vendor or NRE figure has been invented** —
> where a clean quote could not be found, a reasoned range is given and labelled.
> Treat every figure as a starting point to quote back to vendors, not a committed
> cost. Confidence tags: **[High] / [Medium] / [Low]**. Currency is USD for parts,
> AUD for NRE/labour (as sourced), stated per line.
>
> **Design status update (Rev B, 2026‑12‑12).** An **ADR Rev B hardware
> design‑of‑record now exists** — a KiCad schematic (`ADR_RevB.kicad_sch` + exported
> PDF), a PCB layout (`ADR_RevB.kicad_pcb`, DRC run), a **BOM** (`ADR_RevB_BOM.csv`),
> a **pick‑and‑place / CPL** (`ADR_RevB_CPL.csv`), a parts list and an **enclosure
> design guide**, plus the Sync Master and a separate **charge‑distribution board
> (CDB)**. This retires most of the **Option‑A carrier *design* NRE** below (the
> schematic + layout + footprints are done); what remains is **Gerber/fab‑drawing
> export** (not yet in the package), prototype **fab + assembly**, and
> **bring‑up** (`docs/hardware-day.md`). The design uses the **Olimex BB‑ADS1220**
> load breakout (CLK grounded → each ADS1220 on its internal oscillator) — see §3/§4.
> The design files live with the hardware project, not in this firmware repo (only
> `hardware/ADR_RevB_teensy_pinmap.csv` is mirrored here).

---

## 1. Build‑method options by volume

| Volume | Recommended method | Rationale | Conf. |
|--------|--------------------|-----------|-------|
| **Prototype (1–10)** | Hand‑assembled custom carrier (Teensy + breakouts soldered **down**, no header stacks) | Lowest NRE, fastest iteration; modules carry their own regulators/matching, nothing to lay out at RF | High |
| **Small batch (25–100)** | Turnkey PCBA / contract manufacture, **hybrid board** (bare sensor ICs reflowed; Teensy + RFM95W + NEO‑M9N kept as soldered modules) | Hand assembly does not scale past low tens with good yield; a CM buys a controlled BOM + repeatable reflow + inspection | High |
| **Production (250–1000+)** | Turnkey PCBA, single‑board design, automated test; **full custom board only if volume/ruggedness justify it** | Per‑unit labour and consistency dominate; AOI/X‑ray + a documented ATP become essential | High |

**Mechanical driver (don't skip this).** The ADR is an **airdropped ±200 g
device — it exists to measure a shock it must itself survive.** Tall stacked
breakout modules on header pins are a real shock/vibration reliability liability.
Even where modules are kept, **solder them down (no stacking)** and design for
conformal coat or potting. This argument pulls toward a consolidated board *earlier*
than pure BOM arithmetic would. *(Medium)*

---

## 2. The core engineering decision — keep modules vs design a custom board

### Option A — Keep the Teensy 4.1 + sensor breakouts on a custom carrier
- **NRE:** carrier PCB (2–4 layer) + footprints only. *ESTIMATE AUD 3k–12k* design,
  1–2 spins. *(Medium)* — **Rev B update:** the carrier **design** (schematic + PCB
  layout + BOM + placement + enclosure guide) now **exists** (see the Design‑status
  note at the top), so the *design* share of this NRE is largely retired; fab,
  assembly and bring‑up remain.
- **Firmware port cost: zero** — the existing PlatformIO/Teensy‑core firmware runs
  as‑is. *(High)*
- **RF:** none laid out — RFM95W and NEO‑M9N keep their own matching/antenna, so no
  RF redesign and module pre‑testing is preserved. *(High)*
- **Cons:** highest per‑unit cost, largest/tallest board, connector/stack
  reliability under shock, multi‑vendor sourcing a CM cannot cleanly buy, module
  obsolescence risk (incl. the Teensy single‑source note in §5).

### Option B — Custom board, bare i.MX RT1062 + bare sensor ICs
- The i.MX RT1062 is a fine‑pitch BGA (~196‑ball, ~0.65 mm pitch — **exact package
  NEEDS VERIFICATION**) needing a 6–8‑layer controlled‑impedance PCB, external QSPI
  boot flash, PMIC/power sequencing, crystal, USB, SDIO and X‑ray‑inspected BGA
  reflow.
- **The firmware port is the hidden cost and the biggest risk.** The repo's logic
  layer (`src/core`, `include/core`) is HAL‑abstracted and host‑unit‑tested, so it
  ports cleanly — but `app/` and `drivers/` use Teensy/PJRC APIs (`IntervalTimer`,
  `analogWriteFrequency`, `imxrt.h` WDOG1, `SPI1.setMISO`, the PJRC bootloader).
  Bare silicon realistically means NXP's standard boot (QSPI XIP) +
  MCUXpresso/arm‑none‑eabi, **rewriting the low‑level drivers and boot/clock/power
  init**, then re‑validating against the existing host tests on target.
- **NRE ESTIMATE** *(Low–Medium; NEEDS VERIFICATION against real contractor quotes)*:

  | Item | Estimate (AUD) |
  |------|----------------|
  | Schematic + 6–8‑layer BGA/RF layout (~120–300 hrs) | 20k–60k |
  | Prototype fab + assembly, 2–3 spins | 5k–20k |
  | BGA assembly setup, stencil, first‑article X‑ray (CM NRE) | 2k–8k |
  | Firmware port + target bring‑up (driver rewrite, boot, re‑verify; ~150–400 hrs) | 25k–70k |
  | *If* radio laid out as discrete SX1276 (adds RF matching + pre‑compliance; loses module pre‑cert) | +10k–30k |
  | **Total custom NRE** | **≈ 70k–200k+** |

### Hybrid (recommended middle path)
A custom carrier that **reflow‑solders the bare sensor ICs** (ADXL375, ISM330DHCX,
BMP390, DS3231, ADS1220 — all standard LGA/QFN, easy SMD) but **keeps the Teensy
4.1, RFM95W and NEO‑M9N as soldered‑down modules.** Captures most of the ruggedness,
size and CM‑buildability benefit, keeps RF/GNSS pre‑matched (no RF NRE, no firmware
port), and defers the BGA + port NRE. *NRE ESTIMATE AUD 8k–25k.* *(Medium)* — likely
best value for the small‑batch tier and possibly all the way through.

### Crossover
Custom NRE ~AUD 70k–200k against a per‑unit saving of ~USD 150–350 (~AUD 230–530)
gives a BOM‑only break‑even of **~200–600 units**. Weighting ruggedness, potting,
smaller size and sustainment/obsolescence control pulls the sensible crossover to
the **lower end (~200–500 units)** — around the small‑batch → production boundary.
Below ~100 units, modules (Option A or hybrid) win decisively. *(Medium, ESTIMATE)*

---

## 3. Per‑unit component cost (excludes PCB fab / assembly / enclosure)

Modelled as **Prototype** (breakouts, qty‑1) vs **Productionised** (bare parts at
100 / 1000). ADS1220 count assumed **3** (midpoint of 1–5); range shown. All USD,
all ESTIMATE (Dec 2026 distributor listings).

### ADR node

| Line | Proto @1 | Prod @100 (bare) | Prod @1000 (bare) |
|------|---------:|-----------------:|------------------:|
| Teensy 4.1 | 35.50 | 31.50 | 30.00 |
| ADXL375 (±200 g) | 24.95 | 9.76 | 8.50 |
| ISM330DHCX (IMU) | 19.95 | 5.96 | 5.37 |
| BMP390 (baro) | 10.95 | 3.00 | 2.18 |
| NEO‑M9N (GNSS) | 70.95 | 17.56 | 13.00 |
| RFM95W (LoRa) † | 19.95 | 10.00 | 7.00 |
| DS3231SN (RTC) | 13.95 | 9.90 | 9.06 |
| ADS1220 ×3 | 54.00 | 15.57 | 14.10 |
| microSD | 10.00 | 8.00 | 6.00 |
| 18650 ×2 | 14.00 | 8.00 | 6.00 |
| Holder | 6.17 | 4.00 | 3.53 |
| Passives | 2.00 | 0.50 | 0.40 |
| **Component subtotal (3× ADS1220)** | **~282** | **~124** | **~105** |
| Range at 1× / 5× ADS1220 | ~246 / ~318 | ~113 / ~145 | ~96 / ~124 |

† The bare RFM95W module price spans a **wide range** ($16–41 Western distributors
vs ~$5–9 HopeRF‑direct/volume). This is the least‑certain line and a real sourcing
decision — see §4. *(Needs‑verification)*

The proto ADS1220 line is the **Olimex BB‑ADS1220** breakout (the Rev B load
breakout; ~$16–18/ea, re‑quote against Olimex); the productionised columns are the
bare ADS1220 IC. *(Needs‑verification)*

Adding per‑board (from §3.1 below): PCB ~$1–15, assembly ~$1.5–3 (vol), enclosure
~$3–15 (vol) → **all‑in productionised ADR ≈ $115–145 @100, ≈ $100–125 @1000**
(3× ADS1220), vs **~$320–400 all‑in for a one‑off prototype**.

### Sync Master

| Line | Proto @1 | Prod @100 (bare) | Prod @1000 (bare) |
|------|---------:|-----------------:|------------------:|
| Teensy 4.1 | 35.50 | 31.50 | 30.00 |
| NEO‑M9N | 70.95 | 17.56 | 13.00 |
| RFM95W | 19.95 | 10.00 | 7.00 |
| SSD1306 OLED | 8.00 | 3.00 | 2.50 |
| Buttons ×2 | 1.00 | 0.20 | 0.10 |
| LEDs | 0.30 | 0.10 | 0.06 |
| Passives | 2.00 | 0.50 | 0.40 |
| **Component subtotal** | **~138** | **~63** | **~53** |

All‑in productionised Sync Master **≈ $65–90 @100, ≈ $55–70 @1000**.

### 3.1 PCB fab, assembly, enclosure (separate lines, all ESTIMATE)
- **Bare PCB (~100×80 mm, JLCPCB reference):** 2‑layer ~$0.30–2/bd; 4‑layer (ADR,
  mixed‑signal + RF + many parts) ~$0.70–2.5/bd at volume, higher as prototype.
  *(Note a JLCPCB Aug‑2026 FR4 price adjustment — get a live quote.)*
- **Turnkey SMT assembly (JLCPCB economy, labour only, parts excluded):** published
  $8 setup + ~$0.0016/joint, $0.48/bd min, ~$3/feeder for non‑basic parts. ADR has
  many unique non‑basic parts + likely double‑sided → feeder/setup fees dominate at
  low qty: ~$8–20/bd @5, ~$3–6/bd @50, ~$1.5–3/bd @500. Sync Master roughly half.
- **Rugged/sealed enclosure (must survive airdrop):** off‑shelf die‑cast IP67/68
  (e.g. Hammond 1590Z ~$60) at low qty; ~$12–50 mid; custom injection‑mould only
  above ~1k units (**tooling $10k–30k ESTIMATE**). Machined rugged stays $50–200+.

### 3.2 Load links — a separate line that can dwarf the recorder
The ADS1220 only *reads* an external strain‑gauge load link. Industrial tension‑link
load cells run **~$100 (generic) to $1,430–8,400+ (stainless IP67, e.g. Rice Lake
RL2010 / OMEGA LC702)**, each potentially with NIST‑traceable calibration. **Each
ADS1220 channel implies one load link, and this hardware can cost more than the
entire recorder electronics.** Budget it distinctly. *(High that it dominates /
capacity‑specific prices Needs‑verification)*

---

## 4. Top cost drivers & biggest levers

**Top drivers (ADR, productionised @1000, 3× ADS1220 ≈ $105):**
1. **Teensy 4.1 ~$30 (~29 %)** — flat across volume; largest and stickiest line.
2. **NEO‑M9N GNSS ~$13–18** — already bare; little headroom unless the part changes.
3. **ADS1220 stack ~$14 (3×) → ~$24 (5×)** — scales directly with channel count.
4. **DS3231SN TCXO RTC ~$9** — expensive for an RTC because of the TCXO.
5. **ADXL375 ~$8.5–9.8** — high‑g accel premium. Then microSD, batteries, radio.

**Biggest levers:**
1. **Get off breakouts → bare ICs (the #1 lever).** ADR drops ~$282 (proto) → ~$105
   (@1000), ~63 %; Sync Master ~$138 → ~$53. Breakouts carry ~2–4× the bare‑silicon
   markup.
2. **Tackle the Teensy only at scale.** Migrating to a bare i.MX RT1062 (~$9–12 @1k)
   saves ~$18–20/unit but needs the full custom‑board NRE in §2 — pays back only in
   the thousands.
3. **Minimise ADS1220 count** (only the channels truly needed) and buy the **bare IC
   from LCSC (~$2.27 @1k)** vs the **Olimex BB‑ADS1220** breakout used in Rev B
   (~$15–18 — re‑quote against Olimex/distributor) — ~$12–15/channel.
4. **Source RFM95W + passives from LCSC/HopeRF‑direct**, not Western distributors
   (the RFM95W spread is $5–41) — the single most movable, least‑certain line.
5. **Substitute where spec allows** — cheaper RTC if the TCXO isn't essential;
   consumer microSD ($3–6) vs industrial ($15–25) if duty/temperature permit.
6. **Enclosure: buy off‑the‑shelf at low/mid volume; tool up only above ~1k units.**
7. **Context: the load link dwarfs everything** — if the programme buys links too,
   that is where the real money is, not the electronics.

---

## 5. Supply & obsolescence risk
- **Teensy 4.1 is effectively single‑source.** PJRC moved manufacturing/sales to
  **SparkFun in 2025** and is shipping out the last Oregon‑made stock; Adafruit
  retired its listing. No EOL on the i.MX RT1062 chip itself, but confirm long‑term
  module supply before designing it in — this is a sustainment argument for the
  custom‑board path at volume. *(Medium)*
- **Multi‑vendor module BOM** (Option A) is hard for a CM to buy cleanly; the hybrid
  board reduces this.

---

## 6. Test & calibration station needs

| Station | Needs | Existing repo asset |
|---------|-------|---------------------|
| Per‑unit functional test | Pogo/edge fixture + USB‑serial script: rails, each sensor present, SD mount, console self‑checks | ADS1220 `begin()` read‑back‑and‑compare (refuses to arm if a device is missing); console parser; `docs/bench-procedure.md`; `tools/adr_report.py --selftest` |
| **Load‑link calibration (most time‑consuming)** | NATA‑traceable reference load standard (proving ring / reference cell / tension rig), 1–5 ch/unit; capture zero + scale → `CALIB.TXT`; issue a **certificate per unit** | `cal zero`/`cal set` workflow; format authoritative in `docs/calibration-file.md` |
| GNSS fix check | Open‑sky antenna or indoor re‑radiator / record‑replay / simulator (LabSat/Spirent); confirm fix + 1PPS | simulator preferred for a repeatable line |
| RF link check | Reference Sync Master + arm/trigger/sync/roll‑call exercise; spectrum analyser for EIRP pre‑compliance; confirm TX‑inhibit lifts | `docs/radio-protocol.md`; node transmit‑inhibit behaviour |
| SD + timebase check | Write/read a known capture, verify CRC‑32; feed PPS/beacon, confirm error bound; converter round‑trip | `docs/log-format.md`; `tools/adr2csv.py` + `test_roundtrip.py` |

Scale‑up: prototype = manual bench; small batch = scripted semi‑auto test + load‑cal
jig; production = purpose‑built ATE + load‑cal rig + GNSS simulator, each stamping a
per‑unit **ATP record + calibration certificate**.

---

## 7. Compliance & qualification landscape (summary)

Full detail, standard revisions and source links are in §2 of the research record;
the essentials, all tailored to the final build and procurement path:

- **Environmental — MIL‑STD‑810H (2019, CN1 2022);** a *tailoring* standard, levels
  owned by the test programme. Likely methods: **514.8 vibration, 516.8 shock**
  (incl. transit‑drop; the **parachute‑opening + landing shock are the defining
  loads** and may need a tailored profile or a dedicated drop test), **500.6
  altitude, 501.7/502.7 temperature, 507.6 humidity**; possibly 503.7, 506.6, 510.7,
  509.7, 513.8, 520.5. Levels should bound the ±200 g regime the device records.
  *(High framing / level tailoring NEEDS VERIFICATION)*
- **EMC — MIL‑STD‑461** (rev **G** in wide use; rev **H released 2026‑04‑17**;
  which revision a given programme imposes still NEEDS VERIFICATION) applied via
  MIL‑STD‑464 **only if the programme imposes it**. A
  battery‑powered standalone instrument with no wired aircraft interface may not need
  full 461; carried inside an aircraft, the platform authority may impose its limits
  (RE102/RS103 likely; CS/CE often N/A). **Do cheap FCC Part 15 / CISPR‑class
  emissions pre‑compliance early** to de‑risk. *(Medium)*
- **Li‑ion (2× 18650, 1S2P ≈ 26 Wh, <100 Wh):** **UN 38.3** transport qualification
  (T1–T8) + **Test Summary**; product ships as **UN3481** (batteries in equipment),
  air transport **IATA PI 967 Section II** simplified provisions once 38.3 is met.
  Supply a **Li‑ion safety case**; confirm the device **does not charge in flight**.
  *(Medium; exact parameters NEEDS VERIFICATION)*
- **RF — ACMA LIPD class licence, 915–928 MHz** (2015 instrument being remade as a
  **2025 LIPD class licence — NEEDS VERIFICATION which is in force**). Fixed‑channel
  LoRa → **digital‑modulation rows**. The repo's own budget sits well inside: EIRP
  **21.5 dBm (141 mW)** vs ≤1 W, PSD **0.847 mW/3 kHz** vs ≤25 mW/3 kHz, occupied
  919.65–920.15 MHz. **Caveat:** antenna gain (2.0 dBi) / cable loss (0.5 dB) are
  **placeholders** — final EIRP must be **measured**. Likely class‑licensed (no
  individual licence; **RCM** if sold commercially). On a Defence range, expect a
  **Defence frequency clearance / spectrum supportability assessment** before
  transmitting. *(Medium)*
- **Export control — screen before sharing hardware *or* firmware.** US ITAR first,
  then EAR: the parts to screen are inertial sensors + GNSS (ECCNs 7A001/2/3, 7A005);
  the consumer ADXL375/ISM330DHCX/NEO‑M9N are almost certainly below thresholds →
  **likely EAR99, but a formal classification is NEEDS VERIFICATION.** Australia:
  **Defence Trade Controls Act 2012 + DSGL** — the **design/firmware package is
  "technology" and may be more tightly controlled than the hardware**; treat the repo
  as potentially export‑controlled technical data until a DSGL self‑assessment / DEC
  advice says otherwise (note the 2024 UK/US national exemption and the Mar‑2025
  in‑country supply rules). *(Medium, NEEDS VERIFICATION — contact DEC)*
- **Airworthiness / stores clearance — NOT owned by the device maker.** Carriage and
  release from a military aircraft are cleared by the platform's airworthiness
  authority (AU: **DASA under DASR**; stores compatibility historically references
  MIL‑HDBK‑1763 / MIL‑STD‑1289). **The maker supplies integration data** (mass
  properties, dimensions/CG, materials, attachment, battery safety case, EMI/RF
  profile) as an input to someone else's certification. *(Medium–High framing / exact
  AU clause refs NEEDS VERIFICATION)*

---

## 8. Recommended path by volume (conclusion)

- **Prototype (1–10):** hand‑assembled **Option A** carrier (modules soldered down,
  minimise header stacks). Existing bench + cal procedures. No formal qual yet; do
  **RF pre‑compliance (measure EIRP)** and **UN 38.3** if shipping cells. *ESTIMATE
  AUD 3k–12k NRE.*
- **Small batch (25–100):** turnkey **hybrid board** PCBA (bare sensor ICs reflowed;
  Teensy + RFM95W + NEO‑M9N kept as modules — no RF NRE, no firmware port, better
  ruggedness). Build the **ATE + traceable load‑cal rig**. Run **tailored
  MIL‑STD‑810** on representative units; complete **UN 38.3**; confirm **ACMA LIPD**
  + obtain any **Defence range frequency clearance**; start **DSGL/export
  screening**; stand up the formal doc package. *ESTIMATE AUD 8k–25k board NRE +
  separate qual campaign.*
- **Production (250–1000+):** move to a **full custom board (bare i.MX RT1062)** only
  if volume, size/potting, ruggedness and sustainment justify the NRE (**crossover
  ESTIMATE ~200–500 units**); otherwise the hybrid single‑board stays attractive.
  Full qualification + **EMC (MIL‑STD‑461 if imposed)**, production ATE, **DoC/RCM**
  if commercial, complete CM/sustainment. *ESTIMATE custom NRE AUD 70k–200k+,
  dominated by the firmware port + BGA bring‑up.*

**Bottom line on the custom‑board question:** the per‑unit BOM saving is real
(~USD 150–350/unit), but payback is driven as much by ruggedness, size, potting and
defence sustainment as by unit economics. The **hybrid board captures most of the
benefit at a fraction of the NRE and risk** and is the recommended design up to the
production tier; reserve the bare‑RT1062 board for firm volumes ≥ ~250–500 units with
a funded firmware‑port + bring‑up effort.

---
*Costs are Dec‑2026 distributor estimates; NRE and compliance figures are estimates
or NEEDS‑VERIFICATION as tagged. Nothing here is a committed quote, and none of it is
actionable until hardware bring‑up closes the UNVERIFIED list.*
