# Hardware day — first power-up bench procedure

**Read this first.** Nothing in this firmware has run on a Teensy. This procedure
brings a board up for the *first time*, in order, **safest step first**, so that a
wiring or supply fault is caught before it can damage a part or inject bad data.
Do the steps in order. Do not skip ahead to "arm and log" — the early steps exist
to make the later ones safe.

Each step says the **expected reading** and **what to do if it is wrong**. A step
that is wrong is a stop: fix it (or escalate) before moving on.

You will need: a bench PSU with an adjustable **current limit** and a current
display; a multimeter (continuity + DC volts); the Rev B Teensy pin map
(`hardware/ADR_RevB_teensy_pinmap.csv`) and, for the Sync Master, the KiCad
connection list (`hardware/SyncMaster_connections.csv`); and a USB cable. For the
radio steps, a second radio (or the Sync Master) and a dummy load / antenna.
**Do not transmit without a proper antenna or dummy load.**

> **Board revision.** This procedure is for **ADR Rev B** (the authoritative KiCad
> design issued 2026‑12‑12). Rev B removed the shared ADS1220 clock: the load
> breakout is the **Olimex BB‑ADS1220** whose CLK pin is tied to ground, so every
> ADS1220 runs on its **own internal oscillator** (~±2 %) and there is **no common
> clock net**. Teensy pin **33** (`ADC_CLK_T`) is therefore **spare** and the
> default firmware never drives it. Each TENSION channel has its **own DRDY
> interrupt** (pins 15/23/24/25/28) and its **own timestamp per sample**; the
> converter resamples the channels onto one grid. Rev B also brings out
> **`CHG_STAT`=4** (charger status) and **`DOCK_DET`=8** (dock detect), both
> **active‑low**.

The firmware's own aids on the bench:
- **Fake-sensor images** (`adr_struct_fake`, `adr_tension_fake`) exercise the
  timing/SD path with benign constant "sensors", so you can prove the board and
  card before any real sensor is trusted.
- **`begin()` read-back.** The ADS1220 driver reads its config registers back and
  refuses to arm on a mismatch — a mis-wired or missing ADC fails loudly, it does
  not log zeros.
- **Radio is OFF on every boot**, including after a watchdog reset, and the node
  transmitter is **inhibited by default**. You lift inhibit deliberately.

---

## Step 0 — Power OFF: inspect and ring out the board

No power connected. This is the safest possible step and it retires the single
biggest paper-only assumption (the pin map, UNVERIFIED item 16).

0a. **Visual.** No solder bridges, correct part orientation, electrolytics and
    connectors the right way round. 3.3 V parts only — **the Teensy 4.1 is NOT
    5 V tolerant**; confirm nothing feeds >3.3 V into a Teensy pin.
    *If wrong:* rework before any power.

0b. **Dead short check.** Multimeter in continuity/resistance between **3.3 V and
    GND**. Expected: **no short** (a few hundred Ω to some kΩ, falling as bulk
    caps charge — not 0 Ω). *If 0 Ω / beeps:* stop; find the short.

0c. **Pin continuity vs the pin map.** For each net in
    `hardware/ADR_RevB_teensy_pinmap.csv`, ring out the Teensy pin to the device
    pad and confirm it matches. Pay special attention to the nets the firmware
    cares about most: `CS_ADXL`=10, `CS_IMU`=9, the five `CS_LOAD`=14/16/17/20/21,
    the **five per-channel DRDY** lines `DRDY1..5`=15/23/24/25/28, the SPI1 radio
    nets (`SPI1_MOSI`=26, `SPI1_SCK`=27, `SPI1_MISO`=39, `CS_LORA`=38,
    `LORA_INT`=37, `LORA_RST`=36), `CHG_STAT`=4 and `DOCK_DET`=8, I2C 18/19,
    GNSS 0/1 + PPS 5. **Pin 33 (`ADC_CLK_T`) is spare on Rev B** — the Olimex
    BB‑ADS1220 ties CLK to ground, so there is no clock net to the ADS1220s;
    confirm pin 33 is **not** wired to any ADC CLK pad. On the Sync Master,
    confirm the radio is on the **primary** SPI (11/12/13), not SPI1, and the LED
    is on pin 4.
    *If any net disagrees:* the board is wired differently from the pin map the
    firmware was built against. **The code is built to the pin map** — either the
    pin map is stale (update it, re-run `make pins`, rebuild) or the board is
    wrong. Do not power a board whose CS/DRDY nets do not match.

> `tools/test_pins_revb.py` already proves `board_pins.h` matches
> `hardware/ADR_RevB_teensy_pinmap.csv` (and `tools/test_pins.py` keeps the Sync
> Master honest against its CSV). Step 0c proves the *physical board* matches the
> pin map. Both must hold.

---

## Step 1 — First power, current-limited, NO firmware yet

1a. Set the bench PSU to **3.3 V** (if back-feeding the 3.3 V rail directly) or to
    the battery nominal (≈3.7–4.2 V for the 1S pack) into the board's normal
    input, with the **current limit set low first — ~150 mA**. Do not connect USB
    yet if you are powering the 3.3 V rail externally (don't back-feed USB and the
    regulator at once).

1b. Apply power. Expected: current settles to the board's **quiescent** draw
    (regulator + idle MCU brought up by the bootloader, no user firmware running
    yet) — tens of mA, well under the limit; no part gets warm.
    *If it slams into the current limit:* power off; recheck Step 0b/0c; a part is
    shorted or backwards.
    *If a part gets hot:* power off immediately.

1c. Measure the **3.3 V rail** at a test point. Expected: **3.3 V ± a few %**.
    *If low/sagging:* the regulator is loaded or faulty; measure where the current
    is going.

---

## Step 2 — Load a FAKE-sensor image and prove the core

Flash `adr_struct_fake` (motion-role timing) — it needs no real sensors.

```
pio run -e adr_struct_fake -t upload      # hardware only
```

2a. **Boot.** Expected: the board enumerates over USB; the status LED shows the
    documented boot/idle pattern (`docs/led-patterns.md`); the serial console
    responds. The radio stays **off** (by design). Current rises to the running
    idle draw (see the budget in Step 6), still under a raised limit (set ~400 mA
    now).
    *If it does not boot / LED dark:* check the rail (1c), re-flash, check USB.

2b. **SD card.** Insert a known-good FAT/exFAT card. Use the console to confirm
    the card mounts. Expected: card detected, log file opens.
    *If the card fails:* the firmware now *latches* an SD write failure (the
    card-full fix) — it will refuse to arm or stop cleanly rather than log
    nothing. Try another card; confirm SDIO wiring.

2c. **Fake capture.** Arm and trigger a short capture (fake sensors produce benign
    constants / the built-in waveforms). Expected: a file is written; pulling it
    and running `python3 tools/adr2csv.py <file>` yields the DropLab CSV with
    sane columns and gap-free timestamps. This proves scheduler → ring →
    pre-trigger → trigger → `LogWriter` → SD end-to-end on real silicon.
    *If rows are missing / timestamps jump:* note it — this is exactly what the
    NVIC-priority gap (UNVERIFIED item 8) and the PRIMASK wrap (item 9) could
    cause. Capture the serial log and the overrun count from the footer.

2d. **SD write-latency.** Over a longer fake capture, pull the type-4 latency
    records with `tools/adr_report.py`. Expected: worst-case write latency leaves
    ≥50 % of the sample period free. **This is the first real measurement of item
    15** — record the histogram; a slow card here predicts dropped samples at
    2000 Hz.

2e. **Dock / charge interlock (Rev B).** `DOCK_DET`=8 and `CHG_STAT`=4 are both
    **active‑low** (open‑drain, `INPUT_PULLUP`). Exercise them with the board on
    the bench:
    - **Docked (DOCK_DET LOW):** the node must **refuse to arm** and its
      transmitter must be **inhibited** (`DockState::mayArm()` false,
      `transmitInhibited()` true). Pull pin 8 low and confirm an arm attempt is
      refused and no reply transmits.
    - **Undocked (DOCK_DET HIGH):** arming is allowed again (subject to the other
      interlocks). Release pin 8 and confirm.
    - **Charging (CHG_STAT LOW steady):** reported as charging; **not** a fault.
    - **Charger fault (CHG_STAT ~2 Hz flash):** toggling pin 4 at ~2 Hz for ≥2 s
      (≥4 edges) must set `chargerTimerFault()` (BQ24074 safety‑timer flash). A
      single connect/disconnect bounce must **not** trip it.
    *If the logic is inverted* (arms while docked, or treats steady‑LOW charging as
    a fault): the raw‑level convention is wrong — `level_high == true` means the pin
    reads HIGH (idle/undocked/not‑charging). Host‑tested by `test_dock_state`.

---

## Step 3 — Timebase (DS3231 → PPS)

3a. **DS3231.** On I2C (18/19). Confirm the RTC is found and free-runs. Expected:
    time advances; the log header records source = RTC free-run with an error
    estimate. *If not found:* check I2C pull-ups and address.

3b. **GNSS + PPS.** NEO-M9N on Serial1 (RX 0 / TX 1 @ 38400), PPS on pin 5, with
    sky view. Expected: a fix within a few minutes; PPS edges discipline the
    timebase; the header source changes to GNSS and the reported error bound
    drops toward the locked ~8 µs the host model predicts. **This exercises the
    PPS-edge ISR and the adopt-serialisation (items 9/10) for the first time** —
    watch for any backward time step in the log (there must be none).
    *If PPS does not discipline:* confirm pin 5 sees edges on a scope; confirm the
    PPS-edge driver masks interrupts around `adoptModel` (item 10).

---

## Step 4 — Radio (do this with care, antenna/dummy load fitted)

The node transmitter is inhibited by default; the Sync Master boots radio-off.

4a. **Receive first.** With the RFM95W fitted (node: SPI1 26/27/39, CS 38, INT 37,
    RST 36), bring up the driver and confirm the node *hears* a Sync Master
    beacon. Expected: beacon received, de-duplicated by sequence, timebase can
    use it. Receive is never gated.
    *If nothing heard:* the RFM95W register init is a **stub today** (UNVERIFIED
    item 3) — the SX127x init must be written against the datasheet before the
    radio does anything. Expect this step to be where that work lands.

4b. **Transmit (roll-call reply) only with antenna/dummy load and clearance.**
    Lift the node transmit inhibit deliberately (a valid master command does this)
    and confirm a single 0xAE reply goes out in the node's slot. Expected: one
    reply, then the choke holds. **Confirm frequency/power on a spectrum analyser
    against the ACMA/Defence clearance (UNVERIFIED item 2) before transmitting for
    real.**
    *If it transmits unbidden or continuously:* stop — the single-choke/ inhibit
    behaviour is wrong; the host `test_radio_safety` says it should not.

4c. **Beacon latency.** Measure the radio's fixed TX/RX processing delay on a scope
    and fold it into `kBeaconRadioLatencyS` (UNVERIFIED item 11); today it models
    airtime only.

---

## Step 5 — Real sensors, one at a time

Flash the **real** role image for the board under test (`adr_struct` /
`adr_canopy` / `adr_extract` / `adr_tension` / `syncmaster`). Without
`-D ADIS_FAKE_SENSORS`, a motion node reports its sensors absent and **refuses to
arm** until each driver is present — bring them up one at a time.

5a. **ADS1220 load links (TENSION / force nodes).** With a bridge connected,
    `begin()` reads the config registers back. Expected: read-back matches (Reg0
    `0x0E`, Reg1 `0xD4`, Reg2 `0x40`, Reg3 `0x00`) and the node arms; a known load
    reads the expected counts→kN. **This is the measurement that closes UNVERIFIED
    items 4 and (for the 5-ch node) 5/7.**
    *If read-back mismatches:* the node refuses to arm (by design) — the register
    values or wiring are wrong; do not "force" it.

5b. **Per-channel internal-oscillator rate (5-channel TENSION).** Rev B has **no
    shared clock** — each ADS1220 free-runs on its own internal oscillator. Confirm
    **pin 33 (`ADC_CLK_T`) is NOT driven** by the default build (a scope on pin 33
    should show it idle/static, not a ~4 MHz clock), then read back each channel's
    **measured sample rate** from the log header (`channel_rate_hz[0..4]`, printed
    by `adr2csv.py`). Expected: each channel near 2000 SPS within the ADS1220's
    internal-oscillator tolerance (~±2 %); the five rates differ slightly because
    the oscillators are independent. **This closes UNVERIFIED item 5.**
    The optional shared-clock path (`-D ADIS_ADS1220_SHARED_CLOCK`, pin 33 FlexPWM)
    is **inert by default** and only applies to a breakout that exposes CLK — the
    Olimex BB‑ADS1220 ties CLK to ground, so leave it off unless a future board
    wires the clock *and* the datasheet question (does the ADS1220 need a register
    bit to accept an external clock?) is answered. *If pin 33 shows a clock:* the
    shared-clock macro has been enabled in error — do not drive the grounded CLK
    pin of the breakout.

5c. **Per-channel DRDY + timestamp.** Confirm each of the five converters raises
    its **own** DRDY (pins 15/23/24/25/28) and that every sample carries its own
    timestamp — there is no shared sample edge on Rev B. Scope two channels' DRDY
    lines together: they are expected to drift relative to each other (separate
    oscillators), not to fire in lockstep. Confirm each channel's read leaves
    ≥50 % of its period free (item 7), and that `adr2csv.py` groups the per-channel
    streams and **resamples them onto one uniform grid**, reporting each channel's
    measured rate (host-tested by `test_channel_rate`). **This closes UNVERIFIED
    item 7.**

5d. **Motion sensors** (ADXL375, ISM330DHCX, BMP390) as their drivers are written
    — each against its datasheet/library (Rule 11), none is implemented yet.
    **ISM330DHCX breakout (SparkFun):** the firmware talks to it over **SPI**
    (CS 9), so the breakout's **I2C mode must be disabled before fitting** — open
    the SparkFun ISM330DHCX board's I2C jumper(s) (the ones that hold SDX/SCX /
    the I2C pull-ups); left closed, the part stays in I2C mode and will not answer
    on SPI.

---

## Step 6 — 3.3 V current budget per role (ESTIMATES — measure and fill in)

> **These are order-of-magnitude estimates to size the supply, not measured
> values.** Measure the real draw on the bench (Step 1b/2a) and replace them. The
> Teensy 4.1's on-board regulator can supply roughly **250 mA** on the 3.3 V rail;
> the figures below exist to flag which role gets close to that.

Dominant consumers (typical, active, **estimated**):

| Consumer | Est. 3.3 V current | Note |
|---|---|---|
| Teensy 4.1 @ 600 MHz | ~100 mA (can be more) | dominates the base load |
| NEO-M9N GNSS (acquire) | ~25–30 mA | plus any active-antenna LNA |
| SD write burst | tens of mA, transient | peaks during flush |
| RFM95W RX | ~10–12 mA | node radio idles in RX |
| RFM95W TX @ +14 dBm | ~90–120 mA, brief | node: roll-call reply only, inhibited by default |
| Status LED | ~5–10 mA | |
| ADXL375 / ISM330DHCX / BMP390 / DS3231 | ≪ 5 mA total | negligible |
| ADS1220 ×N | ~0.5–1 mA each | the ADC itself is small |
| **Load-cell bridge excitation ×N** | **depends on bridge R** | see below — the real swing on TENSION |

**Per role (estimated steady draw, GNSS tracking, radio in RX, not transmitting):**

| Role | Rough steady 3.3 V draw (est.) | Headroom vs ~250 mA | Watch |
|---|---|---|---|
| STRUCT (500 Hz) | ~130–150 mA | comfortable | SD write peaks |
| CANOPY / EXTRACT (2000 Hz, 1 load link) | ~140–160 mA + 1 bridge | comfortable | SD peaks at 2 kHz |
| **TENSION (5 load links)** | **~140 mA + 5 bridges** | **can be tight or over** | bridge excitation |
| Sync Master | ~130–150 mA | comfortable | TX bursts (has antenna) |

**Why TENSION is the one to watch.** The five load-cell bridges are powered
ratiometrically from the 3.3 V reference, so their excitation current adds
directly to the rail and scales with bridge resistance:

- 350 Ω bridges: ≈ 3.3 V / 350 Ω ≈ **9.4 mA each → ~47 mA for five**.
- 120 Ω bridges: ≈ 3.3 V / 120 Ω ≈ **27.5 mA each → ~137 mA for five**.

With ~140 mA of base/GNSS/SD load, five **120 Ω** bridges would push the TENSION
node toward or past the ~250 mA the on-board regulator can source, especially
across SD-write and (if ever) TX peaks. **Action:** measure the actual TENSION
draw at Step 1b with the bridges connected; if it approaches ~200 mA, power the
3.3 V rail (or at least the bridge excitation) from an **external supply**, not
the Teensy regulator, and re-measure. Confirm the bridge resistance of the actual
load cells before trusting any figure here.

*If the regulator runs hot or the rail sags under load:* that is the symptom —
move the excitation to an external rail.

---

## Step 7 — Sign-off (what "bench-verified" would mean)

A role is bench-verified when, for that board:

- [ ] Step 0 pin continuity matches the CSV (item 16).
- [ ] Measured 3.3 V draw recorded and within the regulator's capability, or on an
      external supply (Step 6).
- [ ] A fake-sensor capture round-trips to correct CSV; overrun count = 0 at the
      role's rate; SD latency leaves ≥50 % period free (items 8, 9, 15).
- [ ] Timebase disciplines from GNSS PPS with no backward time step (items 9, 10).
- [ ] Radio: receives a beacon; transmits only one inhibited-by-default reply, at
      the cleared frequency/power (items 2, 3, 11).
- [ ] ADS1220 read-back passes and a known load reads correct kN; pin 33
      confirmed undriven; each channel's internal-oscillator rate read back from
      the header; per-channel DRDY confirmed independent with ≥50 % period free
      (items 4, 5, 7).
- [ ] EEPROM re-arm + transmit-inhibit flags survive a power cycle and a watchdog
      reset (items 12, 13).
- [ ] Dock interlock: node refuses to arm and inhibits TX while docked
      (DOCK_DET LOW); charger‑timer flash raises `chargerTimerFault()` (Step 2e).

Only when every box is ticked for every role has the firmware been shown to work
**on the hardware**. Until then it is verified against the design on a computer,
and this procedure is the bridge between the two.
