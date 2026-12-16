# ADIS ADR — Market Scan

**Product:** the ADIS ADR — a rugged, battery‑powered, GNSS‑time‑synchronised
multi‑sensor node (±200 g high‑g accel, 6‑axis IMU, baro altitude, up to 5
strain‑gauge load links in kN), common‑UTC timestamping, SD logging, with
multiple nodes armed/triggered/synced over a 915 MHz LoRa link from a Sync Master
console and CSV output for analysis.

> **How to read this.** Every finding is tagged **High / Medium / Low /
> Needs‑verification**. Facts from official or primary sources are tagged higher;
> vendor marketing, dated figures and inferences lower. **All prices are
> order‑of‑magnitude estimates** unless stated, and no vendor, product or price
> has been invented — where something could not be confirmed it is marked
> Needs‑verification. This scan is a desk study; it is not a substitute for direct
> vendor RFQs or a trade‑show (PATCAD) competitor sweep.

---

## 1. Headline findings

1. **The core activity is real, funded and instrumented.** Military airdrop test &
   evaluation is a continuous, institutional activity at dedicated ranges and
   units (US YPG/Natick, UK JADTEU, AU AMTDU), with an active JPADS/LR‑JPADS
   modernisation cycle running through 2026+. *(High)*
2. **No off‑the‑shelf direct competitor was found.** No commercially marketed
   product matches the ADR one‑to‑one — a purpose‑built, GNSS‑UTC‑synced,
   *multi‑node* recorder combining high‑g motion **and** multiple strain‑gauge
   load links with a radio arm/trigger/sync console. The space is served either by
   assembling COTS motion loggers + separate load links + a timing scheme, or by
   government/in‑house instrumentation. **This is the central market gap — and it
   is a "did‑not‑find" conclusion from a bounded search, not proof of
   non‑existence.** *(Medium; exhaustiveness Needs‑verification)*
3. **The pain point is third‑party‑acknowledged.** NASA parachute‑test literature
   describes existing riser‑load methods as unreliable, intrusive and wiring‑prone
   — direct evidence that reliable distributed load capture is an unsolved, valued
   problem, which is the ADR's core value proposition. *(Medium–High)*
4. **The win condition is integration + synchronisation, not "a load cell" or "a
   logger."** Each half of the ADR (motion DAQ; load telemetry) is already well
   served individually; the ADR must win on combining them, time‑correlated across
   many nodes, purpose‑built for the airdrop shock regime. *(Medium)*

---

## 2. Application domains & who buys

| Domain | Named organisations / signals | Confidence |
|--------|-------------------------------|------------|
| US military airdrop T&E | US Army **Yuma Proving Ground** (principal airdrop DT site; hosts biennial **PATCAD**); **DEVCOM Soldier Center / Natick**; **PM Force Sustainment Systems**; Draper (GN&C) | High |
| Australian airdrop T&E (named likely customer) | **AMTDU** (joint RAAF/Army, RAAF Base Richmond) — national aerial‑delivery point of contact per DASA DASDRM S5 Ch5; runs JPADS and heavy‑platform trials | High |
| UK airdrop T&E | **JADTEU**, RAF Brize Norton (~105–108 personnel) — OT&E of stores/vehicles by parachute + personnel parachuting | High |
| Parachute/canopy R&D & primes | **Airborne Systems** (DragonFly/Onyx), **Draper**, **Logos Technologies** — would instrument canopies, risers, platforms | High they exist / Medium they buy recorders |
| Industrial drop / shock / structural (adjacent) | Served by self‑contained shock recorders (Lansmont, SpotSee) rather than synced multi‑node load+motion arrays | Medium (inference) |

**Implication for channel:** selling into airdrop T&E effectively means selling
*to or through* the national test authorities (YPG/Natick, JADTEU, AMTDU) **and/or**
as R&D test‑kit to the parachute primes. *(High / Medium)*

---

## 3. Comparable & competing products

**Framing:** no direct match found (see §1.2). The nearest analogues fall into five
groups; each covers *part* of the ADR's scope.

### 3.1 Miniature rugged flight/crash DAQ — closest functional analogues
- **DTS (Diversified Technical Systems) — SLICE family.** Explicitly markets
  parachute/airdrop testing; measures vibration/strain/accel/force/temp; SWaP‑
  optimised to embed in the test article; MIL‑STD‑810G options; onboard memory +
  streaming. Its parachute page does **not** advertise GNSS‑UTC timestamping or
  multi‑node radio sync (absence of claim, not proof of absence). *Price anchor:* a
  2011 NDIA slide lists SLICE HG ≈ **US$15k per 3‑channel unit** — dated, different
  model; use only to anchor "rugged in‑article DAQ ≈ US$10–30k+/node." *(High specs
  / Low price)*
- **Dewesoft — OBSIDIAN/SIRIUS/KRYPTON.** Strong on exactly the ADR's timing story:
  GPS/GLONASS + PTP, sub‑ns on SIRIUS, "µs accuracy via GPS/IRIG"; rugged −40/+85 °C.
  Quote‑based (typically tens of thousands USD). *(High capability / price
  Needs‑verification)*
- **HBK/Somat — eDAQ/SomatXR.** Very rugged field DAQ, strain‑gauge bridge inputs,
  up to 96 ch / 100 kHz, 20 g enclosure; not airdrop‑specific; eDAQ in last‑time‑buy.
  Quote‑based. *(High specs / price Needs‑verification)*
- **Gantner — Q.series/Q.brixx.** <1 µs inter‑module sync, strong strain front ends;
  oriented to ground/structural/fatigue, not documented airborne. *(Medium–High)*

### 3.2 Wireless synchronised strain/accel nodes — closest *architecture* analogue
- **MicroStrain (HBK, formerly LORD/Parker LORD).** Network‑synchronised wireless
  strain/load/accel nodes; LXRS commonly cited at **±32 µs** node‑to‑node. Nearest
  match to the ADR's multi‑node concept, but over its own radio (commonly 2.4 GHz),
  generally for structural health monitoring not high‑g airdrop. Current specs
  unconfirmed (product page blocked HTTP 403). *(Medium / Needs‑verification)*

### 3.3 Shock/environment recorders — adjacent, single‑unit
- **Lansmont SAVER** and **SpotSee ShockLog** (298 ranges to 200 g; GPS variant):
  self‑contained tri‑axial impact recorders — record peaks/events, not synchronised
  multi‑channel load+motion waveforms, no strain‑gauge load‑link channel. Hundreds
  to low‑thousands USD *(estimate)*. *(High function / price Needs‑verification)*
- *DataPaq* (named in the search brief) is a thermal‑profiling brand — **not** a true
  shock/load analogue. *(Needs‑verification / likely not a competitor)*

### 3.4 Load‑pin / load‑link telemetry — the load‑measurement competitor
- **Straightpoint / Crosby (Kito Crosby) — Radiolink Plus, Wireless Loadshackle,
  LoadConnect.** DNV‑GL type‑approved wireless tension cells, 1–500 t, ±0.1 % FS,
  kN display, INSIGHT software monitors many cells. Covers the *load* half well, but
  as rigging/weighing telemetry — lower sample rates, no synced high‑g motion, no
  documented per‑sample GNSS‑UTC timestamp. *(High existence / Medium capacity
  figures / sync Needs‑verification)*
- **LCM Systems — load pins / in‑line cells.** Used in military parachute‑deployment
  load audits (per a distributor); no dedicated "riser load link" product page
  found. *(Medium)*

### 3.5 Open‑hardware / autopilot loggers — low‑cost DIY alternative
- **PX4/Pixhawk + mRo boards, ULog to SD.** Cheap, flexible, IMU logging pushed to
  ~500 Hz; but COTS IMUs saturate under airdrop shock, no integrated multi‑channel
  strain‑gauge front end, no turnkey arm/trigger/UTC‑sync console. A budget starting
  point, not a defence‑T&E‑grade instrument. *(Medium inference)*

> **Unverified vendor note:** "Wamore" (associated with JPADS airborne guidance)
> could **not** be verified as an instrumentation competitor — do not cite without
> confirmation. *(Needs‑verification)*

---

## 4. Differentiation & positioning

**Gaps the ADR plausibly fills** *(inference, Medium)*:
- **One integrated node = load + motion + altitude + UTC time.** COTS forces a
  system‑integration job (motion logger **+** separate load links **+** a timing
  scheme); the ADR collapses these into one armed, time‑synced node — valuable when
  riser‑tension spikes must be correlated to the opening‑shock acceleration
  transient on a common timeline.
- **Multi‑node common UTC timebase + 915 MHz arm/trigger/sync console** — exactly
  what single‑unit recorders lack, packaged as a purpose‑built airdrop kit.
- **Purpose‑built for the airdrop shock regime** (±200 g high‑g with kN riser loads
  together) vs transport/weighing tools.
- **CSV‑first, analyst‑friendly output** lowers the barrier vs proprietary DAQ
  ecosystems.
- **Cost/portability** potentially well below assembling SLICE + Radiolink + timing
  per instrumented platform *(price‑unverified, Low)*.

**Where COTS already suffices (honest counter‑positioning)** *(Medium)*:
- Pure drop/shock *environment* monitoring → Lansmont/ShockLog are cheaper, proven.
- Single‑article, high‑channel, lab‑grade capture → DTS/Dewesoft/Somat are mature,
  MIL‑STD‑810‑certified, supported.
- Static/slow rigging‑load weighing → Straightpoint/LCM are type‑approved.
- Buyers already in a DTS/Dewesoft ecosystem face switching + certification inertia.

---

## 5. Market size & demand signals (indicative)

- **Top‑down (treat skeptically):** a paid‑report vendor sizes the *precision
  airdrop system* market at ~US$1.8 B (2025) → US$2.8 B (2034), 5.8 % CAGR — no
  methodology shown, and it is the *system* market, not the instrumentation
  sub‑segment. *(Low / Needs‑verification)*
- **Programme signals:** JPADS fielded V1 (2009) → V2 (2015–2020) → V3 (2026,
  daytime vision nav); LR‑JPADS in development. Example contracts: ~US$45 M
  JPADS‑ULW; US$30 M (2014) to Airborne Systems for up to 110 JPADS‑10k. *(Medium)*
- **Recurring test demand:** YPG/PATCAD, AMTDU, JADTEU run continuous national
  trials — a steady institutional demand for airdrop measurement. **No published
  figure exists for the airdrop‑instrumentation sub‑market specifically.** *(High
  that demand is recurring; sub‑market $ unquantified)*

---

## 6. Defence‑T&E procurement realities

- **Governed, gated; test units are gatekeepers.** Airdrop loads need clearances
  from national authorities (US ATTLA, UK JADTEU, AU AMTDU) before use;
  instrumentation that feeds those clearances is bought/operated to those
  standards. *(High)*
- **COTS/MOTS preference.** A bespoke recorder must either clear the bar COTS
  already meets (ruggedisation standards, calibration traceability, data provenance)
  or win on a capability COTS genuinely lacks (the synced multi‑node load+motion+UTC
  niche). *(Medium inference)*
- **Sole‑source/niche justification is plausible but must be earned** — a credible
  "no COTS equivalent" case needs documented calibration provenance, data integrity
  and (for defence) export/security posture. The ADR's existing emphasis on
  calibration‑file format, timebase anchoring and log/CSV provenance is well aligned
  with what a T&E buyer audits. *(Medium)*
- **Primes as a parallel channel.** Airborne Systems / Draper / Logos run their own
  R&D test campaigns; the ADR can sell as test‑kit to primes, not only to ranges.
  *(Medium)*

---

## 7. SWOT positioning summary

**Strengths** — fills a documented gap (reliable distributed riser/sling load
time‑correlated with high‑g motion on a common UTC timebase); one node replaces a
multi‑vendor COTS stack; purpose‑built for the ±200 g + kN regime; CSV‑first;
multi‑node arm/trigger/sync matches how ranges run drops.

**Weaknesses** — incumbents carry MIL‑STD‑810 certification, calibration pedigree,
support and installed‑base trust the ADR must still earn; 915 MHz LoRa is
low‑bandwidth (arm/trigger/sync + timestamped bursts, not raw streaming — message
carefully); load measurement alone is already well served.

**Opportunities** — steady institutional T&E demand + active JPADS/LR‑JPADS cycle;
allied AU/UK/US interoperable‑airdrop pull for a portable, range‑agnostic kit;
sell‑through to parachute primes; adjacent industrial drop/shock spillover.

**Threats** — an incumbent (DTS already markets parachute testing; Dewesoft has the
timing) could add synced multi‑node load kits; COTS‑preference and
certification/export hurdles slow bespoke adoption; low‑cost open hardware erodes
the budget end; headline market‑size confidence is weak.

---

## 8. What still needs verifying (before relying on this commercially)

- **"No direct competitor"** is a bounded‑search conclusion — confirm via a PATCAD
  trade‑show scan and direct vendor RFQs. *(Needs‑verification)*
- **All prices** are order‑of‑magnitude estimates (the only concrete figure, SLICE
  HG ≈ $15k/3‑ch, is a 2011 slide for a different model) — get current quotes from
  DTS, Dewesoft, HBK, Straightpoint. *(Needs‑verification)*
- **MicroStrain current specs** (RF band, rates, onboard logging) — page blocked.
- **"Wamore"** as a competitor — unverified; do not cite.
- The University of Arizona thesis *"Enhanced Air Delivery Instrumentation"* is
  directly on‑topic but was access‑blocked; retrieve via a library route — it
  likely details the exact instrumentation gap this product targets.

---

### Sources (primary/official first)
- US Army YPG airdrop DT facilities & PATCAD — army.mil/article/226974, /291590
- JPADS development (Natick/PM FSS/Draper) — army.mil/article/108382, draper.com
- AU AMTDU & DASA DASDRM S5 Ch5 — australiandefence.com.au, defenceconnect.com.au, dasa.defence.gov.au
- UK JADTEU — raf.mod.uk, gov.uk
- NASA riser‑load reliability — ntrs.nasa.gov 20130011075, 19690023304
- DTS parachute testing — dtsweb.com/project/parachute-testing
- Dewesoft OBSIDIAN/SIRIUS — dewesoft.com/products/obsidian, /sirius-xr
- HBK Somat — hbkworld.com / hbm.com
- Straightpoint/Crosby — thecrosbygroup.com, kitocrosby.com
- JPADS programme/contracts — army.mil/article/290910, defenseindustrydaily.com
- *(Full URLs retained in the research record; paid‑report and blocked sources flagged above.)*

---
*Desk study — findings confidence‑tagged; prices are estimates; confirm with direct RFQs before commercial reliance.*
