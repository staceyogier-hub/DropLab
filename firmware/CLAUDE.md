# CLAUDE.md — ADIS ADR Firmware (Teensy 4.1)

## What this is
Firmware for the **ADIS Airdrop Data Recorder (ADR)** node and its **Sync Master**. Each ADR is a
Teensy 4.1 carrier that samples motion / load sensors through an airdrop or external-lift event,
timestamps every sample on a common UTC timebase, and logs a compact binary stream to SD. A host
converter turns that stream into the exact **DropLab** CSV schema for analysis. The Sync Master and
the ADRs talk over a 915 MHz LoRa **control** link only (arm / trigger / sync / ping).

It lives in `firmware/` as a self-contained PlatformIO project, separate from the DropLab analyser
at the repo root (which keeps its own `CLAUDE.md`).

> **Reconciliation note.** The original reference sketches were lost when a previous cloud container
> was replaced, so this project was built to the written hardware spec rather than ported. They have
> since been **restored** and are committed frozen in `reference/firmware/` (`ADR_Firmware.ino`,
> `SyncMaster.ino`, `config.h`, `RingBuffer.h`, `README.md`) as the Rule 10 / Rule 5 authority;
> `reference/PROVENANCE.md` records the full reconciliation. The firmware matches the reference on
> every shared contract (control packet proven byte-for-byte, CSV schema, state machine,
> vz-negative-for-descent, pre-trigger ring, pin map, role/rate enums). Owner-decided divergences
> (3.0 s/12.0 s windows, 2.5 g/5.0 kN + 50 ms time-based trigger, 20 dBm TX, host-side vz) were
> applied 2026-12-11. The authoritative **KiCad connection lists** are also restored
> (`hardware/*.csv`); `include/board_pins.h` is reconciled pin-by-pin and `tools/test_pins.py` keeps
> it honest in `make test`. Note the reference sketches are **scaffolds** — `readImu`/`readGnss`/
> `readHighG` are TODO stubs — so they are authority for the contract and tunables, not driver code.
> Nothing hardware-specific is invented (Rule 11).

> **Rev B reconciliation (12 Dec 2026).** The authoritative KiCad **ADR Rev B** design was issued and
> the firmware/tests/docs reconciled to it. Three design facts changed: **(1) no shared ADS1220
> clock** — the load breakout is the **Olimex BB-ADS1220** with CLK tied to ground, so every ADS1220
> runs on its **own internal oscillator** (~±2 %); pin 33 is **spare** (the firmware never drives it
> by default), each TENSION channel has its **own DRDY interrupt** (15/23/24/25/28) and its **own
> timestamp**, the log carries a per-channel **`LoadSample`** record (type 5) + a per-channel measured
> rate in the header (`channel_rate_hz[12]`), and `tools/adr2csv.py` **resamples** the channels onto
> one uniform grid. The once-a-second "channels out of step" cross-check (`core/channel_sync.h`,
> `test_channel_sync`) is **removed**, replaced by `core/channel_rate.h` + `test_channel_rate`.
> **(2)** a re-issued Teensy pin map (`hardware/ADR_RevB_teensy_pinmap.csv`; pin numbers unchanged) is
> gated by `tools/test_pins_revb.py`; Rev B brings out **CHG_STAT (pin 4)** and **DOCK_DET (pin 8)**,
> both active-low (`core/dock_state.h` + `test_dock_state`: a docked node must not arm and inhibits
> TX). **(3)** the IMU breakout is the **SparkFun ISM330DHCX** (its I2C jumpers must be opened for
> SPI — see `docs/hardware-day.md`). The optional shared-clock path survives behind
> `-D ADIS_ADS1220_SHARED_CLOCK` (inert by default; `tools/test_ads1220_clock.py` proves the default
> build leaves pin 33 undriven). The full KiCad Rev B design-of-record (schematic, PCB, BOM, CPL,
> enclosure) lives with the hardware project, not in this repo; only the pin map is mirrored here.

## Hard rules (do not violate)
1. **No network code of any kind.** No Wi-Fi, Bluetooth, Ethernet, USB networking or cloud calls.
   The only radio is the 915 MHz LoRa link, used for **arm, trigger, sync and ping** packets.
   **Never transmit sensor data over it.**
2. **Hardware-timed sampling.** Sample cadence comes from `IntervalTimer` and sensor DRDY
   interrupts — never from `loop()` / `delay()`.
3. **Nothing slow in the sampling path.** No heap, no `String`, no blocking SD writes in the sample
   path. Samples go into a fixed ring buffer drained by a lower-priority task.
4. **Never drop samples silently.** Count overruns and write the count into the log file.
5. **Binary log on node + host converter** to the exact DropLab CSV schema. A TENSION node emits
   **one `node_id` per channel** (e.g. `SLING-L1`..`SLING-L4`, `SLING-APEX`).
6. **UTC-seconds-as-double timebase**, disciplined in priority order **GNSS PPS > Sync Master
   beacon > DS3231 free-run**. Record the source and the estimated error in the file header.
7. **Triggers**: `TRIG_G_THRESHOLD`, `TRIG_KN_THRESHOLD`, radio, and manual mark, each with
   `PRETRIGGER_S` of history retained. Record every trigger's source and time.
8. **Config split.** Build-time tunables in `config.h`. Per-unit calibration constants live in a
   text file on the SD card keyed by node ID, never compiled in — one image serves every unit of a
   role.
9. **HAL behind interfaces.** All logic compiles and runs in the PlatformIO `native` env with fake
   sensors, and every module is host-unit-tested.
10. **The shared sync packet layout in `SyncMaster.ino` is fixed.** Do not change it without
    changing both ends.
11. **Do not invent sensor register values or library calls.** If unsure of a register, a mode bit
    or a library API, read the library source in `.pio/libdeps/` or ask for the datasheet page. Mark
    anything unverified with a comment starting `UNVERIFIED` and list all such items in the summary.
12. **Report honestly.** When a step is finished, report what was built, the exact commands run,
    their output, and what could not be verified. Never describe a build or test as passing unless
    it was actually run in this session.

## Hardware (ADR carrier, Teensy 4.1)
**All signals are 3.3 V. The Teensy 4.1 is NOT 5 V tolerant.**

| Device | Role | Bus | Pins |
|--------|------|-----|------|
| ADXL375 | high-g accelerometer | SPI | CS 10 |
| ISM330DHCX | IMU (accel + gyro), swappable | SPI | CS 9 |
| BMP390 | barometric altitude | I2C (`Wire`) | SDA 18 / SCL 19 |
| NEO-M9N | GNSS + 1PPS | UART (`Serial1`) | RX 0 / TX 1 @ 38400, PPS pin 5 |
| RFM95W | 915 MHz LoRa (control only) | **SPI1** (node) / **SPI** (Sync Master) | node: MOSI1 26 / SCK1 27 / MISO1 39; Sync Master: MOSI 11 / MISO 12 / SCK 13; both: CS 38 / INT 37 / RST 36 |
| DS3231 | RTC (timebase fallback) | I2C (`Wire`) | SDA 18 / SCL 19 |
| ADS1220 ×≤5 | load-link ADC (Olimex BB-ADS1220) | SPI mode 1 (bus **SPI**) | CS 14/16/17/20/21; **per-channel DRDY 15/23/24/25/28** (internal osc, no shared clock; pin 33 spare, opt-in CLK behind `-D ADIS_ADS1220_SHARED_CLOCK`) |
| LED | status | GPIO | pin 2 |
| Charge status | BQ24074 CHG (Rev B) | GPIO (active-low) | pin 4 (`kChargeStatus`) |
| Dock detect | dock/charge-present (Rev B) | GPIO (active-low) | pin 8 (`kDockDetect`) |
| Battery sense | 2:1 divider, 1S2P 18650 | ADC | A8 / pin 22 |
| SD card | binary log | SDIO | built-in socket (SdFat `SdioConfig(FIFO_SDIO)`) |

ADS1220 load link: SPI mode 1, turbo, 2000 SPS, PGA 128, ratiometric with REF on REFP0/REFN0, bridge
on AIN0/AIN1. **Bus split (open questions #3/#7, resolved):** the sampled SPI sensors (ADXL375,
ISM330DHCX, every ADS1220) share **SPI** (SCK 13 / MOSI 11 / MISO 12) and are touched **only from the
sampling interrupt once armed**; the **RFM95W moves to SPI1** (MOSI1 26 / SCK1 27 / MISO1 39, with
`SPI1.setMISO(39)`; CS 38 / INT 37 / RST 36) and is touched **only from the main loop**. Drivers set
the SPI mode per transaction. **The Sync Master is a different board:** it samples nothing, so its
RFM95W sits on the **primary SPI** (MOSI 11 / MISO 12 / SCK 13) — see `pins::master` — not SPI1.
Authoritative pin source: the Rev B Teensy pin map `hardware/ADR_RevB_teensy_pinmap.csv` (node), gated
by `tools/test_pins_revb.py`, and the Sync Master KiCad list `hardware/SyncMaster_connections.csv`,
gated by `tools/test_pins.py` (the Rev A `ADR_carrier_connections.csv` is retained for history);
`include/board_pins.h` is cross-checked pin-by-pin and any drift fails `make test`.

## Sampling architecture (open question #3, resolved; Rev B clocking)
- **STRUCT (500 Hz):** the `IntervalTimer` tick drives the sample (unchanged).
- **Force nodes (CANOPY / EXTRACT / TENSION):** the **ADS1220 DRDY falling edge is the sample clock** —
  the load channel is **timestamped and read inside the DRDY interrupt**, never on an IntervalTimer
  tick; the IMU on a force node is read on the **same edge**. The row rate is therefore the
  converter's true rate (nominally 2000 SPS ± oscillator tolerance); every row carries its **true
  timestamp**. `tools/adr2csv.py` resamples to a uniform grid and reports the **measured** rate,
  because the downstream filters assume uniform sampling.
- **TENSION, up to 5 channels (Rev B default — independent oscillators):** there is **no shared clock**.
  The Olimex BB-ADS1220 breakout ties CLK to ground, so **each ADS1220 free-runs on its own internal
  oscillator** (~±2 %) and pin 33 is **spare** (never driven). Each channel has its **own DRDY
  interrupt** (pins **15 / 23 / 24 / 25 / 28**) and is **read and timestamped on its own edge**; the
  per-frame `TensionSample` carries a per-channel µs edge-offset, and the LOG writes one per-channel
  **`LoadSample`** record (channel + its own absolute timestamp + kN). The node measures each
  channel's rate (`core/channel_rate.h`) and writes it to the header (`channel_rate_hz[12]`);
  `tools/adr2csv.py` groups per channel and **resamples onto one uniform grid** (aligned channels →
  identity → bit-exact; skew → distinct per-channel rates). Each channel's read must leave **≥ 50 %
  of the period free**. (The removed Rev A design used a common pin-33 clock + channel-0 DRDY + a
  once-a-second out-of-step cross-check; `core/channel_sync.h`/`test_channel_sync` are deleted.)
- **TENSION opt-in shared clock (`-D ADIS_ADS1220_SHARED_CLOCK`):** restores a common external clock on
  pin 33 (FlexPWM, `kAds1220ExternalClock=true`). **OFF by default and inert**; it applies only to a
  future breakout that exposes CLK, and whether the ADS1220 needs a register bit to accept an external
  clock is still an open datasheet question (Rule 11). `tools/test_ads1220_clock.py` proves the default
  build sets `kAds1220ExternalClock=false` and that `kLoadAdcClkOut` (pin 33) is referenced only inside
  the driver's `startExternalClock()`.
- **Dock / charge interlock (Rev B, `core/dock_state.h`):** `DOCK_DET` (pin 8) and `CHG_STAT` (pin 4)
  are active-low. A **docked** node (DOCK_DET low) **must not arm** and **inhibits its transmitter**;
  a ~2 Hz CHG_STAT flash is surfaced as a BQ24074 charger-timer fault. Host-tested by `test_dock_state`.
- **Bus safety:** the sampling interrupt is highest priority; **no main-loop code touches SPI after
  arming** (a debug-build assertion catches any violation); pre-arm sensor configuration happens from
  the main loop with the sampling interrupt disabled. Radio I/O is on SPI1 in the main loop, so
  beacon/roll-call traffic cannot delay or drop a sample.
- **UNVERIFIED:** the ADS1220 internal-oscillator frequency tolerance, the per-channel DRDY attach on
  pins 15/23/24/25/28, and the ≥ 50 % period read budget — all host-modelled, not measured on hardware.
  The opt-in shared-clock path (pin 33 availability, external-clock register bit) remains an open
  datasheet question and is isolated/inert until confirmed.

## Node roles (one firmware image per role, chosen by a build flag)
The role is selected by `-D ADIS_ROLE=ADIS_ROLE_*` per PlatformIO env — never by editing `config.h`.

| Role | Sample rate | Sensors | Env |
|------|-------------|---------|-----|
| `STRUCT` (platform/load corners, load centre-top) | 500 Hz | high-g, IMU, baro | `adr_struct` |
| `CANOPY` (mains) | 2000 Hz | high-g, IMU, baro, 1 load link | `adr_canopy` |
| `EXTRACT` (extraction parachute) | 2000 Hz | high-g, IMU, baro, 1 load link | `adr_extract` |
| `TENSION` (up to 5 load links) | 2000 Hz | ADS1220 ×≤5 (CS 14/16/17/20/21) | `adr_tension` |
| Sync Master (beacon / arm / trigger TX) | — | — | `syncmaster` |

## Build & test
PlatformIO (`pip install platformio`; installed in this session at 6.2.0). External libraries are
pinned to exact versions in `platformio.ini` (currently `greiman/SdFat@2.3.1`; sensor/radio libs are
added and pinned as each driver is implemented against its datasheet — Rule 11).

Via the Makefile:
- `make build-all` — build all five firmware images (`pio run`).
- `make test` — the full host gate: Unity suites (`pio test -e native`), the adr2csv round-trip,
  the uniform-resample check, the **per-role end-to-end "what is sampled is what comes out" test**
  (`tools/test_end_to_end.py`, incl. the TENSION skew case), the **pin gates** (`make pins`), and the
  bench-report self-test.
- `make pins` — the pin/clock gate: `tools/test_pins.py` (Rev A node + Sync Master vs the KiCad
  lists), `tools/test_pins_revb.py` (`board_pins.h` vs the Rev B pin map
  `hardware/ADR_RevB_teensy_pinmap.csv`, via `tools/dump_pins.cpp` board `node_revb`), and
  `tools/test_ads1220_clock.py` (default build leaves spare pin 33 undriven; shared clock is opt-in);
  any drift fails, naming the net.
- `make size` — build and print flash/RAM usage per image.
- `make clean` — remove build artefacts.

Or directly: `pio run -e adr_canopy`, `pio run -e adr_canopy -t upload` (hardware only),
`pio test -e native`. `-Wall -Wextra` apply to project `src/` only (`build_src_flags`), so
third-party warnings never mask ours.

### Build results (this session)
All five production images **plus the two fake-sensor bench images** (`adr_struct_fake`,
`adr_tension_fake`) build successfully at `-Wall -Wextra`
(`pio run` + `pio run -e adr_struct_fake -e adr_tension_fake`). Project code is **warning-free
across all seven images**, and `pio test -e native` builds warning-free too — the
`-Wformat-truncation` in `core/master_app.cpp` `renderDisplay()` (Sync Master OLED satellite/source
counters) is fixed by clamping each counter and holding it in an `unsigned char` printed with the
matching `%hhu` length modifier. The unsigned-char type bounds the directive to three digits
(0..255) **by type alone**, so the compiler proves the field fits without relying on value-range
propagation — the warning is therefore gone at **every** optimisation level, including the `-O0`
native host build. (An earlier `int` clamp (commit `507fd57`) only silenced it where VRP runs, e.g.
the `-O2` Teensy images; `pio test -e native` at `-O0` still flagged all three `snprintf`s.)
Host-tested by `test_display_satellite_count_is_bounded`, which fails without the clamp. Verified
this session: `pio run` + the two fake images report **0 warnings** (`grep -c warning:` over each
build log) and `pio test -e native` is **0 warnings, 161/161 host tests passing**. The sampling path
and the timebase compile clean. The
full test gate (`make test`) is
**161/161 Unity host tests passing** across 24 suites (ring buffer, pre-trigger window, sample
scheduler, disciplined timebase, **µs-counter-wrap survival** (`test_timebase_wrap`),
**source-change continuity + lock-free model publish** (`test_timebase_discontinuity`),
trigger engine incl. debounce, binary log format + CRC-32, **log-writer card-full latch**
(`test_log_writer_cardfull`: a rejected SD write latches `writeFailed()`, the writer stays open for a
clean stop, and the latch is sticky), node
state machine, watchdog stall-detector + restart-yields-two-files, calibration store, console
parser, LoRa packet codec + link + roll-call/loss/inhibit/gating/airtime, **Sync Master app**
(`test_syncmaster`), **radio-during-logging** (`test_radio_logging`), **per-channel measured sample
rate** (`test_channel_rate`, Rev B — replaces the removed shared-clock `test_channel_sync`),
**Rev B dock/charge interlock** (`test_dock_state`: a docked node must not arm + inhibits TX,
active-low, BQ24074 charger-timer flash), ADS1220 command/register/decode helpers + **default build
leaves spare clock pin 33 undriven**, **typed-hex golden
vectors** (`test_golden_vectors`: arm/trigger/sync + reply, byte-for-byte), **radio safety
behaviours** (`test_radio_safety`: single-bit-flip rejection, valid-CRC-wrong-magic, replayed-arm,
disarm-while-logging, hears-nothing-keeps-logging, node-transmit-inhibit, and roll-call identity
honesty — a node answers only with a recognised roster id, stays silent when un-provisioned/unrostered
rather than masquerade or collide in slot 0), **spectrum/EIRP/PSD +
beacon-latency guard** (`test_spectrum`), **log file naming + finish()-truncates-tail**
(`test_log_naming`: `<id>_<index>.BIN`, sanitised/capped id, next-free-index probe, truncate-on-finish
after the footer), **timebase RTC-anchor honesty** (`test_time_anchor`: a failed/absent RTC leaves the
timebase error "unknown" rather than claiming RTC-grade time for a fabricated epoch; a valid RTC
reading adopts exactly `kRtcErrorS`)) **plus the host
round-trip integration test**
(`tools/test_roundtrip.py`: firmware-written file → `adr2csv.py` bit-exact for values and exact to
the microsecond for time; truncated file still readable; corrupted byte detected as fatal; timestamp
gap reported; **a pre-allocated power-loss tail recovered** — records salvaged, unwritten padding
stopped at and reported, open question #10) **plus the uniform-resample / measured-rate test** (`tools/test_resample.py`: a ±2 %
off-nominal **motion** (CANOPY) log produces gap-free rows that `adr2csv --resample` maps to a uniform
grid and reports the measured rate — 2040 Hz fast, 1960 Hz slow; the TENSION path *always* resamples,
covered by the end-to-end skew case below) **plus the per-role end-to-end
"what is sampled is what comes out" test** (`tools/test_end_to_end.py`:
`tools/make_waveform_capture.cpp`, built once per role, feeds known waveforms — ramp / 10 Hz sine /
a step at t=2.000 s / descending-altitude ramp — through the REAL sampling → ring → pre-trigger →
trigger → `LogWriter` path with fake sensors, then checks the converted CSV has the exact DropLab
header, each channel in the right column/sign/units with imu/gyro correctly absent, blanks that are
blank-not-zero, the step landing exactly at t=2.000000, one `node_id` per TENSION channel (a
per-channel **`LoadSample`** record resampled onto one grid — aligned channels share a single `t_s`),
a gap-free row count matching the real rate, calibration provenance travelling with the file, **plus a
Rev B TENSION skew case** (per-channel edge skew → five distinct measured rates (2000.0..1923.1 Hz),
each written to the header `channel_rate_hz`, `adr2csv` reports every channel's rate and states it
resampled onto one grid, and the trigger keeps its true time t=2.000000), and the four fault paths
behaving — overrun counted + written to the footer +
non-zero adr2csv exit, a footer-less power-cut still readable, a single corrupted byte fatal by the
record-area CRC, and a full card stopping the capture cleanly with the file closed) **plus the
bench-report self-test**
(`tools/adr_report.py --selftest`: a synthesised capture is reported correctly and `adr2csv` skips
the type-4 write-latency records).

Measured (host, simulated radio) from the LoRa suite: at the **500 kHz** default a 14-byte control
packet's time-on-air (SF7/BW500/CR4-5, preamble 8, explicit header, CRC on) is **11.584 ms** and a
22-byte reply **14.144 ms** (the formula is also anchored at BW125 = 46.336 ms); EIRP **21.5 dBm
(141 mW)** and PSD **0.847 mW/3 kHz** are far under the ACMA 915-928 digital-modulation limits (1 W,
25 mW/3 kHz), occupied band 919.65-920.15 MHz inside 915-928; arm / trigger / disarm each reach all
12 nodes under a 30 %-loss link within the retransmit budget (**12/12, 12/12, 12/12**); a corrupted
packet never arms or triggers; a single flipped bit, a valid-CRC-wrong-magic frame and a replayed
(stale-sequence) arm are all rejected; two nodes disciplined to the same beacon agree to **1.0 µs**.
The full byte-for-byte protocol, spectrum budget and sequence/inhibit/roll-call rules are written up
in `docs/radio-protocol.md`.
The radio-during-logging suite confirms that with the radio on its own bus (SPI1), an hour of
beacon/roll-call traffic concurrent with 2000 Hz logging causes **zero late or missed samples and zero
overruns**, whereas forcing both onto one bus does produce misses — i.e. the bus split is load-bearing,
not decorative.

**What this session added:** the node capture **state machine** (`core/node_state.h`,
IDLE/CONFIG/ARMED/LOGGING/POST/OFFLOAD with Rule-7 triggers incl. tension-as-trigger), a
**watchdog** stall-detector (`core/watchdog.h`) + EEPROM re-arm persistence so a restart during a
capture opens a **new, non-overlapping file**, the **calibration store** (`core/calibration.h`, SD
text file keyed by node id — Rule 8) and **console parser** (`core/console_parser.h`), the
**reconstructed LoRa control packet** (`core/control_packet.h`, 14 bytes — **UNVERIFIED**, Rule 10)
and link logic (`core/radio_link.h`), and a wired `main.cpp` (node) + `syncmaster.cpp` (Sync Master).
A new **write-latency diagnostic record** (type 4) lets the bench report histogram real SD write
latency; `tools/adr_report.py` and `docs/bench-procedure.md` cover the acquisition soak. The
**ADS1220 load-link driver** (`drivers/ads1220_load_adc`, with datasheet-derived helpers in
host-tested `core/ads1220.h`) is now implemented from the TI SBAS501D register detail and wired into
the TENSION node (counts → kN via the SD calibration store); its `begin()` reads the config
registers back and compares, so a missing or mis-wired device makes the node refuse to arm rather
than log zeros. Register values are **UNVERIFIED** until read back on hardware (Rule 11).

**What the current session added (Sync Master + OQ#3/#7):** the whole Sync Master application logic
now lives framework-free in `core/master_app.{h,cpp}` (`MasterController` behind `IFrameTx` /
`IEventSink` / `IConsoleOut` ports, host-tested by `test_syncmaster`): absolute-UTC gating that
refuses to arm before time is valid, the arm/trigger/disarm safety interlocks (hold ≥ 1 s *or* typed
confirm, trigger only when armed, refuse-arm-if-a-node-is-silent unless a logged override, every
command sent 3× under one sequence number), transmit inhibit (console/button → RADIO OFF, for
aircraft), the 0xAE roll-call receive path, an SD event log and a 4-line OLED model that inverts on
fault, and a boot-safe start (radio **off** on every boot, incl. watchdog reboot — chosen because
the reset cause cannot be read without an unverified register, Rule 11). `syncmaster.cpp` is now a
thin hardware wiring of that controller (RFM95W on SPI1, buttons on pins 2/3, open-drain wired
trigger on pin 6, status LED on pin 4). On the node side, `main.cpp` gained the char-command +
disarm + 0xAE-reply path, a DRDY-driven sample scheduler for the force nodes (`app/drdy_scheduler`),
the SPI/SPI1 bus split with a debug-build assertion (`app/bus_guard`) that traps any main-loop SPI
touch after arming, and (TENSION) the once-a-second 5-channel data-ready cross-check
(`core/channel_sync.h`) that raises a fault and flags rows if a channel falls out of step. The
ADS1220 driver got the 500 µs RESET→WREG delay, the pin-33 FlexPWM external-clock start
(`analogWriteFrequency`/`analogWrite`, documented Arduino API — no invented register), a
`readAllRaw()` / `dataReadyMask()` for the shared-interrupt read, and an **isolated, inert**
clock-source step pending the datasheet question. `tools/adr2csv.py` gained opt-in `--resample` to a
uniform grid + a measured-rate report (default behaviour unchanged, so the bit-exact round-trip still
holds). All of the above is **host-tested but not hardware-run**; see the UNVERIFIED list.
*(**Superseded by the Rev B reconciliation** — see below and the Rev B note at the top: the shared
clock and the channel-0 cross-check were removed, `core/channel_sync.h` → `core/channel_rate.h`, and
the pin-33 external-clock start now lives only behind `-D ADIS_ADS1220_SHARED_CLOCK`.)*

**What the current session added (end-to-end sample→CSV verification + two honest fixes):** a per-role
end-to-end proof that *what is sampled is what comes out*. `tools/make_waveform_capture.cpp` (built
once per role) feeds known waveforms into fake sensors and runs them through the **real** acquisition
path (`app/sampling.cpp` Sampler → `core/ring_buffer.h` → `core/pretrigger.h` →
`core/node_state.h`/`core/triggers.h` → `core/log_writer.h`), then `tools/test_end_to_end.py`
converts with `adr2csv.py` and verifies every CSV cell against the sensor ground truth (right column,
sign, units; imu/gyro never leak into a column; blanks blank-not-zero), the step at exactly
t=2.000000, one `node_id` per TENSION channel sharing a single `t_s`, a gap-free row count matching
the real rate, and the four fault paths. Two gaps found and fixed under Rule 1:
(1) **the node did not detect a full card / failed SD write** — `main.cpp` ignored the return of
`LogWriter::begin()`, `drainToWriter()` and `flush()`, so a card that filled mid-capture would have
left the node "logging" while writing nothing. `LogWriter` now has a sticky **`writeFailed()`** latch
(set on any rejected record write, host-tested by `test_log_writer_cardfull`), and `main.cpp` acts on
it: a failed `begin()` at arm raises a fault and refuses to log; a mid-capture write failure stops the
capture cleanly (best-effort footer, file closed, fault raised, controller walked back to IDLE).
(2) **calibration provenance was an unverifiable flag** — the header carried only a
`calibration_in_use` bit (set merely from "a node id was loaded"). The log header (v1, additively, in
previously-reserved bytes 272–367) now carries the exact **per-channel `cal_zero` + `cal_scale`** the
node used; `calibration_in_use` is set only when every active load channel truly has a non-zero scale
(so an uncalibrated capture is flagged, not silently scaled by defaults); and `adr2csv.py` prints the
zero/scale/channel/calibration-id or a clear `UNCALIBRATED` line. The DropLab analyser HTML is not in
this checkout, so item 5 validates the produced CSV against the **documented** schema (exact header
line + loads-without-edits), which `test_end_to_end.py` checks. **Rule 1 holds:** a tree + dependency
scan finds no Wi-Fi/Ethernet/BLE/TCP/UDP/HTTP/USB-network code or headers anywhere; the only external
lib is `greiman/SdFat` (SD) and the only radio is the LoRa control `IRadio`. Everything here is
**host-tested, not hardware-run**.

**What the current session added (Rev B hardware reconciliation, 12 Dec 2026):** reconciled the
firmware, tests and docs to the authoritative KiCad **ADR Rev B** design (see the Rev B note at the
top). The shared ADS1220 clock is **gone** — each device runs on its own internal oscillator, pin 33
is spare, and the opt-in survives behind `-D ADIS_ADS1220_SHARED_CLOCK`. Each TENSION channel now has
its own DRDY and timestamp: `TensionSample` carries per-channel µs edge offsets (sizeof 32 → **56 B**),
the log writes one per-channel **`LoadSample`** record (type 5) and a per-channel **measured** rate in
the header (`channel_rate_hz[12]` @ offset 368), and `tools/adr2csv.py` groups per channel and
**resamples onto one uniform grid** (TENSION now always resamples; aligned → bit-exact). Removed
`core/channel_sync.h` + `test_channel_sync`; added `core/channel_rate.h` + `test_channel_rate` (per-
channel rate meter) and `core/dock_state.h` + `test_dock_state` (Rev B dock/charge interlock, pins
CHG_STAT 4 / DOCK_DET 8, active-low — a docked node won't arm and inhibits TX, BQ24074 flash fault).
New gates in `make pins`: `tools/test_pins_revb.py` (board_pins vs `hardware/ADR_RevB_teensy_pinmap.csv`
via `dump_pins` board `node_revb`) and `tools/test_ads1220_clock.py` (default build leaves pin 33
undriven; shared clock opt-in). `tools/make_waveform_capture.cpp` gained a TENSION `skew` mode and the
generators (`make_capture.cpp`, `adr_report.py`) emit per-channel `LoadSample`; `test_end_to_end.py`,
`test_roundtrip.py` and `test_resample.py` were updated (the last repurposed to a motion log).
`docs/log-format.md`, `docs/hardware-day.md`, `docs/verification-report.md` and the five
`docs/product/*` were reconciled. **Still host-tested, not hardware-run.**

Measured timebase worst-cases (simulated 30 ppm fast, 0.003 ppm/s drifting crystal): locked error
**8.1 µs** (≪ 100 µs target); after PPS loss the reported error bound stays above the true error for
the full 10 min (true 574 µs vs reported 3728 µs at 600 s, minimum margin 2 µs); a single 10 ms-off
pulse is rejected with the fit unchanged; and across UNLOCKED→BEACON→GNSS→HOLDOVER→re-lock the worst
backward step is **0 µs** (time never goes backwards).

Flash used is ~150–153 KB of the 8 MB part (code+data+headers; ~2 %). Teensy 4.1 RAM is two 512 KiB
banks: RAM1 (DTCM, stack + fast vars) and RAM2 (OCRAM, where the acquisition buffers are placed via
`DMAMEM`). Two buffers live in RAM2 per sampling role: the small ISR→main **ring** (drain-slack only)
and the rolling **pre-trigger history** window (`PRETRIGGER_S`). The figures below are this session's
`make size` (`teensy_size`) output on the Rev B reconciliation branch; the **RAM1 free** column is
`teensy_size`'s "free for local variables", which counts FASTRUN code copied into DTCM, so it is lower
than earlier hand-figures. **Rev B note:** `TensionSample` grew from 32 to **56 bytes** (per-channel
edge offsets), so the tension role's buffers now match the motion roles' and its RAM2-free dropped
from ~58 % to **28.2 %**.

| Env | FLASH used | RAM2 used | RAM2 free | ring + pre-trigger (RAM2) | RAM1 free (stack) |
|-----|-----------|-----------|-----------|---------------------------|-------------------|
| adr_struct (500 Hz) | 150,524 | 103,520 | 420,768 (80.3%) | ring 126×56 + hist 1500×56 = 91,056 B | 350,144 (66.8%) |
| adr_canopy (2000 Hz) | 150,524 | 376,544 | 147,744 (**28.2%**) | ring 501×56 + hist 6000×56 = 364,056 B | 350,112 (66.8%) |
| adr_extract (2000 Hz) | 150,524 | 376,544 | 147,744 (**28.2%**) | ring 501×56 + hist 6000×56 = 364,056 B | 350,112 (66.8%) |
| adr_tension (2000 Hz) | 152,572 | 376,544 | 147,744 (**28.2%**) | ring 501×56 + hist 6000×56 = 364,056 B | 349,952 (66.8%) |
| syncmaster | 91,132 | 12,416 | 511,872 (97.6%) | none | 408,928 (78.0%) |

**Pre-trigger sizing, 2000 Hz roles:** the history window is `rate × PRETRIGGER_S` = `2000 × 3.0` =
6000 samples (reference value; raised from 2.0 s on 2026-12-11 to match the restored reference —
see `reference/PROVENANCE.md`); the ring is `rate × 0.25 s` (≥64) for SD write-latency bursts only.
All three 2000 Hz roles (canopy/extract, 56-byte MotionSample; and in Rev B the tension role too, now a
56-byte `TensionSample`) leave **28.2 % of RAM2 free** (147,744 B) and ~67 % of RAM1 free — just under
the self-imposed 30 % guideline but ~147 KB in absolute terms, an accepted trade for the longer
pre-event window. (Before Rev B the 32-byte `TensionSample` left ~58 %; the per-channel edge offsets
grew it to 56 B.) `PRETRIGGER_S` and the ring seconds are tunables in `config.h`.

## Folder layout
```
firmware/
  platformio.ini     # envs: native + adr_struct/adr_canopy/adr_extract/adr_tension/syncmaster
  Makefile           # build-all / test / size / clean
  CLAUDE.md  README.md  .gitignore
  include/
    config.h         # build-time tunables; compile-time role -> rate + sensor set + ring capacity
    board_pins.h     # authoritative pin map (from the carrier connection list)
    platform.h       # DMAMEM/FASTRUN placement macros (no-ops on host)
    core/            # framework-free headers (host-testable)
      ring_buffer.h  pretrigger.h  scheduler.h  sample_record.h  sample_stats.h
      timebase.h  triggers.h  node_state.h  watchdog.h  calibration.h  ads1220.h
      console_parser.h  control_packet.h  radio_link.h  log_format.h  log_naming.h  log_writer.h
      time_anchor.h    # boot RTC-anchor gate (OQ#12): onRtc only on a real reading; NullRtc till DS3231
      channel_rate.h   # Rev B: per-channel measured sample rate (independent ADS1220 oscillators)
      dock_state.h     # Rev B: dock/charge interlock (CHG_STAT 4 / DOCK_DET 8, active-low)
    hal/             # pure-virtual device interfaces (Rule 9): clock/sensors/gnss/rtc/radio/io + hal.h
    app/             # Teensy app headers: sampling/serial_console/power/node_watchdog
                     #   + fake_target_sensors.h + teensy_clock.h + interval_scheduler.h
    sim/             # header-only HAL fakes for the native env (incl. MemoryLogSink)
  src/
    main.cpp         # ADR node entry: wires scheduler->sampler->ring->writer + state machine/console/radio
    syncmaster.cpp   # Sync Master entry: 1 Hz beacon + console roll-call (empty for ADR roles)
    core/            # timebase/ triggers/ node_state/ calibration/ console_parser/ control_packet/
                     #   radio_link/ log_format/ log_writer .cpp  (host + Teensy)
    app/             # sampling.cpp  interval_scheduler.cpp  serial_console.cpp  power.cpp  node_watchdog.cpp
    drivers/         # Teensy HAL drivers: sd_log_sink.cpp (real, SdFat), battery_adc.cpp,
                     #   ads1220_load_adc.cpp (real, SPI), rfm95_radio.cpp (stub); other sensors TBD
  test/              # Unity host suites: ring_buffer/ pretrigger/ scheduler/ timebase/ trigger/
                     #   log_format/ log_writer_cardfull/ log_naming/ time_anchor/ node_state/ watchdog/
                     #   calibration/ console/ radio/ ads1220/ channel_rate/ dock_state/ syncmaster
  tools/             # adr2csv.py (log -> DropLab CSV; TENSION per-channel resample), adr_report.py
                     #   (bench report), make_capture.cpp (generator), make_waveform_capture.cpp
                     #   (per-role end-to-end generator, drives the REAL sampling path; TENSION skew
                     #   mode), test_roundtrip.py, test_resample.py, test_end_to_end.py,
                     #   pins_from_csv.py + dump_pins.cpp + test_pins.py (Rev A node + SyncMaster),
                     #   test_pins_revb.py (Rev B pin map) + test_ads1220_clock.py (pin 33 spare gate)
  hardware/          # ADR_RevB_teensy_pinmap.csv (Rev B node, authoritative) +
                     #   SyncMaster_connections.csv + ADR_carrier_connections.csv (Rev A, history)
  docs/              # log-format.md (binary log format v1), bench-procedure.md, led-patterns.md,
                     #   calibration-file.md (SD CALIB.TXT format: node_id + per-channel zero/scale,
                     #   counts->kN, per-role examples; authoritative spec for core/calibration.h),
                     #   radio-protocol.md (LoRa control protocol: wire layout, CRC, sequence rules,
                     #   transmit inhibit, spectrum/EIRP/PSD, beacon latency, roll-call),
                     #   verification-report.md (what V1..V8 checked + results, defects+fixes, the
                     #   complete UNVERIFIED list with the bench check that closes each, binary hashes),
                     #   hardware-day.md (first power-up bench procedure, safest step first, per-role
                     #   3.3 V current budget),
                     #   product/ (01 datasheet, 02 component pack, 03 market scan, 04 production &
                     #   cost, 05 documentation requirements — reconciled to Rev B)
```
`core/` is Arduino-free so it compiles and is tested on the host (native env builds only `src/core`).
`app/` and `drivers/` are Teensy-only. The sample type and ring capacity are chosen at compile time
from the role flag.

## DropLab CSV schema (the host converter's output target)
`node_id, t_s, ax_g, ay_g, az_g, roll_deg, pitch_deg, yaw_deg, alt_m, vz_mps, tension_kN`
- `t_s` on the common synchronised timebase; `vz` negative for descent; `tension_kN` blank for
  non-load-link nodes. The node logs raw sensor values; the converter derives `roll/pitch/yaw` and
  `vz` (fusion stays off the node — **decided host-side**, 2026-12-11, open question #5: keeps the
  real-time path lean per Rule 3 and preserves the raw inputs; the reference's on-node vz path was an
  unimplemented TODO).

## What is real vs skeleton
- **Real + host-tested (the core):** `core/` — SPSC ring buffer with overrun counting, pre-trigger
  history window, sample scheduler (native `ManualSampleScheduler`), the **disciplined `Timebase`**
  (PPS/beacon least-squares fit with outlier rejection, holdover with growing error bound, and an
  UNLOCKED/BEACON/GNSS/HOLDOVER state machine whose changes are logged — Rule 6), the **trigger
  engine** (G/kN/radio/manual, fires on the first over-threshold sample with a time-based re-trigger
  debounce, matching the reference), the **node capture state machine**
  (`core/node_state.h`: IDLE/CONFIG/ARMED/LOGGING/POST/OFFLOAD, arm refusals, pre/post-trigger
  windows, re-arm-onto-fresh-file), the **watchdog stall detector** (`core/watchdog.h`, timing model
  for the HW watchdog), the **calibration store** (`core/calibration.h`, SD text format — Rule 8),
  the **console parser** (`core/console_parser.h`), the **LoRa control codec + link** (
  `core/control_packet.h` + `core/radio_link.h`: CRC-16 frame, sequence de-dup, roll-call), the
  **ADS1220 helpers** (`core/ads1220.h`: command encoders, register values, 24-bit sign-extension and
  the data-format maths), and the
  versioned binary **log format + streaming `LogWriter`** with CRC-32 (sample, trigger, time-state,
  write-latency and — Rev B — per-channel load-sample records, truncated to the written length on
  `finish()`), the **log file naming**
  helper (`core/log_naming.h`: non-destructive `<id>_<index>.BIN`, OQ#10), the **boot RTC-anchor gate**
  (`core/time_anchor.h`: `anchorFromRtc` feeds `Timebase::onRtc()` only on a real `IRtc` reading, OQ#12)
  — plus the HAL interfaces +
  fakes (`MemoryLogSink`). The host tools are
  real: `adr2csv.py` (binary → DropLab CSV, with power-loss tail recovery), `adr_report.py` (bench
  report), `make_capture.cpp` (generator using the real log code) and `test_roundtrip.py`. The
  `SdLogSink` driver is verified against SdFat 2.3.1 sources (incl. `FsFile::preAllocate` /
  `truncate()` / `exists()` for Rule 7 + OQ#10).
- **Wired (real logic, HW layer thin / UNVERIFIED):** `main.cpp` (node) wires the full capture path
  (hardware-timed `IntervalTimerScheduler` → sampler → ring → `LogWriter` → `SdLogSink`, ~1 Hz flush)
  to the state machine, calibration, console, power and radio link, with SD write-latency
  instrumentation; `syncmaster.cpp` runs the 1 Hz beacon + console roll-call. `app/serial_console`
  is a real line-reader over the core parser; `app/power` reads the battery monitor; `app/teensy_clock`
  extends `micros()` to a 64-bit monotonic clock; `app/node_watchdog` programs the Teensy WDOG1
  registers (vendor map — **UNVERIFIED**, not run on hardware this session); `drivers/battery_adc`
  reads the divider via `analogRead`; `drivers/ads1220_load_adc` configures and reads the ADS1220
  load links over SPI (register config from the datasheet, read back and compared in `begin()` —
  **UNVERIFIED** until confirmed on hardware). The boot timebase anchor now goes through
  `core/time_anchor.h` (`anchorFromRtc` + `NullRtc`): it feeds `Timebase::onRtc()` only on a real
  `hal::IRtc` reading, so with no DS3231 driver yet the clock stays honestly "unknown" rather than
  claiming RTC-grade time — the beacon feed is wired, PPS and the DS3231 driver are still to come
  (open question #12).
- **Stubs / absent (no invented behaviour, Rule 11):** `drivers/rfm95_radio` is an IRadio **stub**
  (begin() returns false, ops no-op) — the control-link logic is wired but inert until the SX127x
  register init is written against the datasheet. The **TENSION** role now drives real ADS1220 load
  links, but without `-D ADIS_FAKE_SENSORS` the **motion** roles' sensor HAL inputs are still null, so
  those nodes report their required sensors **absent and refuse to arm** (honest); the fake-sensor
  bench images substitute `app/fake_target_sensors` (benign constants) to exercise the timing/SD
  path. The remaining sensor drivers (ADXL375, ISM330DHCX, BMP390, NEO-M9N, RFM95W, DS3231) are not
  written — awaiting datasheets, one at a time.

## UNVERIFIED items (carry forward until confirmed)
> **Status (read this first).** The firmware has been **verified against the design on a computer; it
> has NOT run on the hardware.** Do not describe it as qualified, cleared or ready for flight.
> `docs/verification-report.md` holds the consolidated, numbered UNVERIFIED list *with the exact bench
> check that closes each item*, plus what every verification round checked and the firmware binary
> hashes; `docs/hardware-day.md` is the first-power-up procedure that works through them. The list
> below is the detailed working copy.
>
> **Pin-map source of truth:** `hardware/ADR_carrier_connections.csv` and
> `hardware/SyncMaster_connections.csv` (restored KiCad connection lists). `include/board_pins.h` is
> reconciled to them pin-by-pin and `tools/test_pins.py` (in `make test`) fails on any drift — but the
> match is on paper only; no net has been continuity-checked on a physical board yet.

- **LoRa control packet** (`core/control_packet.h`) is now **reconciled byte-for-byte** against the
  restored reference `SyncMaster.ino` (Rule 10): magic `0xAD`, command, u16 sequence (LE), f64 epoch
  (8-byte IEEE-754 double, `memcpy` LE — master UTC seconds at transmit, sub-second),
  CRC-16/CCITT-FALSE over bytes 0-11 (LE) = 14 bytes. Proven identical by a 5-vector
  (A/T/S/P/D) diff of `encode()` vs the reference `broadcast()` and pinned by `test_golden_vectors`;
  the reference is committed frozen in `reference/firmware/SyncMaster.ino` (see
  `reference/PROVENANCE.md`). Open question #2 is closed for the command packet. The **0xAE reply /
  roll-call** path is this firmware's own extension (the reference node never transmits); it is kept
  by owner decision and is not part of the reference contract. (`app/radio_protocol` and the old
  `hal::ControlPacket` were removed; the codec now lives in `core/`.)
- **LoRa radio parameters** (`config.h`: `kLoraFrequencyHz` 919.9 MHz, `kLoraBandwidthHz` **500 kHz**,
  `kLoraTxPowerDbm` **20** (owner decision 2026-12-11, matching the reference's 20 dBm for link margin;
  needs the RFM95W PA_BOOST/PaDac path in the unwritten driver), `kLoraAntennaGainDbi` 2.0 /
  `kLoraCableLossDb` 0.5 **placeholders**, `kLoraDutyCyclePercent` 1, `kLoraBeaconPeriodMs` 1000) are
  all marked `UNCONFIRMED - ACMA LIPD` — confirm band edges, power, antenna gain and any duty limit
  against the current determination (and any Defence frequency clearance) before transmitting.
  Computed from these values (`test_spectrum`, `docs/radio-protocol.md`): EIRP 21.5 dBm (141 mW) ≪ 1 W
  (8.5 dB under), PSD 0.847 mW/3 kHz ≪ 25 mW/3 kHz (~29× under), occupied
  919.65-920.15 MHz inside 915-928 — well within the ACMA 915-928 **digital-modulation** rows.
  **Finding:** the 1 Hz SYNC beacon is ~1.158 % duty at 500 kHz, which exceeds the self-imposed
  `kLoraDutyCyclePercent = 1`; the 915-928 digital-modulation rows impose **no** mandatory duty limit,
  so the 1 % is advisory — raise it or slow the beacon if a hard duty budget is imposed. The 500 kHz
  default (was 125 kHz) trades ~6 dB link budget for ~4× lower airtime/duty and lower PSD; re-evaluate
  range on the bench (owner kept 919.9 MHz + BW500 and raised power to 20 dBm rather than reverting to
  the reference's 125 kHz). The 14-byte command layout is now reconciled against the reference (Rule
  10, above); `test_golden_vectors` pins the exact wire bytes both ends must agree on.
- **`drivers/rfm95_radio`** is a stub (no SX127x register init). **`app/node_watchdog`** programs
  WDOG1 from the framework `imxrt.h` register map but has **not been run on hardware** this session;
  its timing is host-modelled by `core/watchdog.h` only. **`drivers/battery_adc`** uses `analogRead`
  with a documented 2:1 divider, not a register-level ADC setup.
- **ADS1220 load link** (`core/ads1220.h` + `drivers/ads1220_load_adc`): register values (Reg0 0x0E,
  Reg1 0xD4, Reg2 0x40, Reg3 0x00) are from the supplied TI SBAS501D detail and host-pinned, but not
  yet read back on a real device. **Rev B:** each device free-runs on its internal oscillator (no
  shared clock) and carries its own DRDY (pins 15/23/24/25/28); the frame `TensionSample` holds a
  per-channel µs edge offset and the log writes one `LoadSample` per channel per frame with its own
  timestamp. The per-channel DRDY interrupt attach and SPI-bus arbitration against the main-loop radio
  are host-modelled (open question #7) and must be measured before flight. `begin()`'s
  read-back-and-compare means a missing device fails arming, not silent zeros.
- **SD write-latency record** (type 4) and its `main.cpp` instrumentation are host-tested for
  format/CRC, but the latency *values* are only meaningful on real hardware (bench procedure).
- **`kNodeIndex` placeholder — REMOVED.** A node's roll-call identity is now solely its SD
  calibration `node_id` (Rule 8); the old `kNodeIndex=0` fallback (which made a node with no id reply
  as `PLT-FL`) and `nodeRollCallId()` are gone. The reply decision is `rollCallReplyPlan()`
  (`core/radio_link.cpp`): answer only with a recognised roster id, else stay silent (owner decision
  2026-12-12). What remains UNVERIFIED is only that this has not been exercised on real radios.
- `include/board_pins.h` is now **reconciled against the Rev B Teensy pin map**
  (`hardware/ADR_RevB_teensy_pinmap.csv`, node, via `tools/test_pins_revb.py`) and the Sync Master
  KiCad list (`tools/test_pins.py`), both in `make test`. Every net matches (node SPI1 radio 26/27/39,
  Sync Master SPI radio 11/12/13, **per-channel DRDY 15/23/24/25/28**, CHG_STAT 4, DOCK_DET 8; **pin 33
  spare**). These are CSV/pin-map-confirmed on paper; they remain **not measured on a physical board**
  (no hardware this session). The Teensy-core pin tables confirm 26/27/39 are valid MOSI1/SCK1/MISO1
  and that SPI1's default MISO1 is pin 1 (the GNSS TX), so the node's `SPI1.setMISO(39)` is required.
- **Per-channel ADS1220 internal-oscillator rate** (Rev B — no shared clock): each device free-runs on
  its internal oscillator; the **internal-oscillator frequency tolerance** (nominal ~±2 %) and that the
  **five channels differ as expected** are UNVERIFIED on hardware. **Pin 33 must read undriven** on the
  default build (gated on-host by `tools/test_ads1220_clock.py`; confirm on a scope). The opt-in shared
  clock (`-D ADIS_ADS1220_SHARED_CLOCK`, pin 33 FlexPWM ~4.096 MHz) is isolated and inert; its CLK-pin
  availability and whether the ADS1220 needs a **register bit to accept an external clock** remain an
  outstanding datasheet question (no invented register value, Rule 11).
- **Per-channel DRDY-driven sampling + per-channel timestamps** (Rev B): the per-channel measured rate
  is host-modelled and host-tested (`core/channel_rate.h`, `test_channel_rate`), but the five DRDY
  interrupt attaches (pins 15/23/24/25/28), the edge-to-timestamp path, and the ≥ 50 % period
  read-budget have **not been measured on hardware**. The Rev A shared-clock cross-check
  (`core/channel_sync.h`) is removed.
- **Rev B dock/charge interlock** (`core/dock_state.h`, pins CHG_STAT 4 / DOCK_DET 8, active-low): the
  policy (a docked node must not arm + inhibits TX; BQ24074 ~2 Hz flash = charger-timer fault) is
  host-tested (`test_dock_state`), but the pin polarity, pull-ups and BQ24074 behaviour are **not
  measured on hardware**.
- **ADS1220 RESET→WREG delay** of 500 µs (`delayMicroseconds(500)`) is added per the supplied
  datasheet direction; UNVERIFIED on hardware.

### Sampling-path timing audit findings (carry forward)
- **Boot timebase anchor overstated time quality — FIXED (OQ#12).** Both entry files used to call
  `g_time.onRtc(g_clock.ticks(), 0.0)` unconditionally at boot. `onRtc` adopts the RTC error bound
  (`config::kRtcErrorS`, ±1 s), so a node with neither GNSS nor a beacon would write a capture header
  claiming `est_time_error_us = 1,000,000` — RTC-grade time — for a fabricated 1970 epoch, when the
  honest pre-anchor bound is the "unknown" sentinel (1e9 s). On hardware an analyst could have trusted
  that ±1 s to correlate the drop against other instruments. The anchor is now gated through
  `anchorFromRtc()` (`core/time_anchor.h`): `Timebase::onRtc()` is fed **only** when
  `hal::IRtc::readUtc()` returns a valid reading. With no DS3231 driver yet (Rule 11), `NullRtc` fails
  the read, so the timebase keeps its honest "unknown" bound and the header truthfully records
  undisciplined time. Host-tested by `test_time_anchor` (fails if the gate is removed). The beacon feed
  (`onBeacon`, f64 UTC) is wired; PPS + the DS3231 driver remain open (OQ#12).
- **Timebase model is read in the sampling ISR — now published lock-free.** `Timebase::toUtc()`
  runs in the sampling ISR (`app/sampling.cpp` `onSampleTick`) while the main loop (`onBeacon`/
  `onRtc`) and the future PPS ISR (`onPpsEdge`) rewrite the affine model. The model is now published
  by filling an inactive buffer and swapping an atomic pointer (`core/timebase.{h,cpp}` `adoptModel`,
  mirroring the `core/ring_buffer.h` SPSC doctrine), host-tested by
  `test_timebase_discontinuity::test_model_publish_is_atomic`, so a reader can no longer observe a
  torn (half-updated) model. **Remaining hardware-day item:** only ONE context may `adoptModel()` at
  a time; the on-target PPS-edge driver must serialise its adopt against the main-loop beacon adopt
  (a brief interrupt mask). The logic already makes PPS and beacon time-exclusive (beacon
  early-returns while PPS is fresh, `timebase.cpp`), but the driver must preserve that.
- **Sampling-interrupt priority is not set (UNVERIFIED / design gap).** This file and
  `app/drdy_scheduler.h` say the sampling interrupt must be highest priority, but neither
  `IntervalTimerScheduler::start` (`src/app/interval_scheduler.cpp`) nor `DrdyScheduler::start`
  (`src/app/drdy_scheduler.cpp`) sets an NVIC priority — both run at the Teensy default (128). A
  concurrent equal-priority ISR (USB, SysTick, a future PPS edge) can delay servicing a sample edge
  and add jitter to the ISR-entry timestamp. The value must be chosen and bench-validated (Rule
  11/3), so it is deliberately NOT set blindly; `IntervalTimer::priority()` is the documented hook
  for the timer path, and the GPIO/DRDY path needs the vendor IRQ mapping confirmed on hardware.
- **µs-counter wrap is covered.** The 32→64-bit tick extension lives in host-testable
  `core/tick_extend.h` (used by `app/teensy_clock.h` inside its PRIMASK critical section) and is
  tested across the 2³² µs (~71.6 min) wrap by `test_timebase_wrap`. UNVERIFIED only in that the
  PRIMASK save/restore sequence itself is not bench-run.
- **CANOPY/EXTRACT force-node DRDY is inert (observation).** A non-fake CANOPY/EXTRACT build selects
  `DrdyScheduler` on `kLoadAdcDrdy0` (`src/main.cpp`) but instantiates no ADS1220 and sets
  `setSensorsHealthy(false)`, so it refuses to arm; that DRDY sample-clock path stays inert until the
  motion-sensor drivers are written.
- **Build warning — FIXED.** `core/master_app.cpp` `renderDisplay()` used to emit
  `-Wformat-truncation` on the Sync Master OLED satellite/source counters (each `%d` into the
  21-col line). An earlier clamp (commit `507fd57`) stored the clamped value in an `int`; that
  silenced the warning only where value-range propagation runs (the `-O2` Teensy images), but the
  `-O0` native host build (`pio test -e native`) still flagged all three `snprintf`s — the compiler
  proved only the clamp's *upper* bound and assumed the `int` could still be a large negative
  (`[-2147483648, 9]`). The counters are now clamped (satellites 0..99, source 0..9) and held in an
  `unsigned char` printed with `%hhu`, which bounds the directive to three digits (0..255) **by type
  alone** — no VRP needed — so the warning is gone at every optimisation level, native build
  included. A no-op for every real value. Host-tested by
  `test_syncmaster::test_display_satellite_count_is_bounded` (fails without the clamp). All seven
  images build at `-Wall -Wextra`, and `pio test -e native` builds, with **zero warnings**.

### Radio-protocol verification findings (carry forward)
- **Roll-call identity honesty — FIXED (owner decision 2026-12-12, silent until provisioned).** A node
  answers the Sync Master roll-call (0xAE ping) in a slot derived from its SD `node_id`'s index in the
  12-entry roster. The node code used to carry a `kNodeIndex=0` placeholder: a node with **no**
  `node_id` replied **as `PLT-FL`** (a false "present" for that corner), and an unrostered id was
  coerced into **slot 0** (collision). The reply decision is now `rollCallReplyPlan()`
  (`core/radio_link.cpp`): a node answers **only** with a recognised roster id; an
  un-provisioned/unrostered node stays **silent** rather than masquerade or collide. Receive is never
  gated, so a silent node still logs; the master shows it as non-answering (honest). `kNodeIndex` and
  `nodeRollCallId()` were removed. Host-tested by `test_radio_safety` (`test_rollcall_silent_*`,
  `test_rollcall_replies_in_assigned_slot_for_rostered_id`), shown to fail against the old
  masquerade/coerce behaviour. Not yet exercised on real radios.
- **Node transmit inhibit added (was a gap).** Before this pass only the Sync Master had a transmit
  inhibit; the node's reply path (`serviceReplyQueue` → `g_radio.send`) had none, so a node could
  transmit in/near an aircraft. `NodeLink` now owns a transmit inhibit (default **INHIBITED**),
  `NodeLink::transmit()` is the single choke (checks the flag, hands bytes to `hal::IRadio` only when
  enabled), `src/main.cpp` persists it in EEPROM (so a watchdog restart does not clear it) and lifts it
  only once a valid master command is heard. Receive is never gated. Proven by `test_radio_safety`
  (`test_node_transmitter_inhibited_by_default_no_hal_send`). The EEPROM persist itself is **UNVERIFIED
  on hardware** (same status as the re-arm flag). The EEPROM record magic was bumped `ADR1`→`ADR2` for
  the layout change, so an upgraded board re-inits to the safe default (transmitter inhibited).
- **Beacon latency models airtime only.** `kBeaconRadioLatencyS = kLoraAirtimeS` (now 11.584 ms at
  BW500), asserted equal by `test_spectrum`. The radio's fixed TX/RX processing delay (PA ramp, FIFO,
  interrupt latency) is **not** included and must be measured on the bench and folded in before flight.
- **Bandwidth default moved 125 kHz → 500 kHz** for lower PSD/airtime/duty (item 6). This changed the
  computed `kLoraAirtimeMs` (46.336 → 11.584 ms); `test_radio`'s airtime test was updated to pin the
  formula at BOTH BW125 (46.336) and BW500 (11.584) and to check the config constant against the
  formula at the *configured* bandwidth (not weakened — strengthened). Range impact UNVERIFIED on bench.
- **Self-imposed 1 % duty is exceeded by the 1 Hz beacon** (~1.158 % at BW500); ACMA 915-928
  digital-modulation imposes no duty limit, so this is advisory (see the LoRa parameters UNVERIFIED item).

### End-to-end sample→CSV verification findings (carry forward)
- **Card-full / SD-write failure was undetected (now fixed).** `src/main.cpp` ignored the return of
  `LogWriter::begin()`, `Sampler::drainToWriter()` and `LogWriter::flush()`, so a card that filled
  mid-capture left the node in LOGGING writing nothing (a Rule 4 violation). Fixed with a sticky
  `LogWriter::writeFailed()` latch (host-tested, `test_log_writer_cardfull`) that `main.cpp` acts on:
  a failed arm-time `begin()` raises a fault and refuses to log; a mid-capture failure stops the
  capture cleanly (best-effort footer, sink closed, controller walked to IDLE, serial fault). The
  **≤ 1 s loss on power-cut is the 1 Hz flush** (`main.cpp` loop, `g_writer.flush()` every 1000 ms);
  the host test proves the file is still readable with no footer, but does not itself re-measure the
  1 s bound (no wall clock on the host).
- **Log header v1 extended additively for calibration provenance.** Per-channel `cal_zero` (i32×12 at
  offset 272) and `cal_scale` (f32×12 at 320) now live in previously-reserved header space;
  `format_version` stays **1** because the record layout is unchanged and old files read back as
  zeros. A real pre-existing capture written by the old firmware would show `calibration_in_use` with
  no per-channel numbers — harmless here as there are no hardware-written files yet, but note it if the
  reference analyser is restored (open question #11).
- **`adr2csv.py` now prints calibration provenance** (zero/scale/channel/id, or `UNCALIBRATED`). This
  is report-only; the CSV columns and the bit-exact round-trip are unchanged.
- **Not hardware-run.** The whole end-to-end path is exercised on the host with fake waveform sensors;
  real sensor drivers, the SD card and the actual converter rate remain UNVERIFIED on hardware.

## Open questions (resolve before writing drivers / freezing the log format)
1. **Reference files — RESTORED.** The reference sketches and config are committed in
   `reference/firmware/` and the connection lists in `hardware/*.csv`; `reference/PROVENANCE.md` holds
   the reconciliation. Nothing outstanding here.
2. **Sync packet layout — RESOLVED.** `core/control_packet.h` is reconciled **byte-for-byte** against
   the restored `SyncMaster.ino` (5-vector diff identical, pinned by `test_golden_vectors`). The
   **LoRa radio parameters** were decided with the owner (919.9 MHz, BW500, 20 dBm) but remain
   `UNCONFIRMED - ACMA LIPD` until checked against the class licence (and any Defence clearance). The
   **node-id → roll-call index** mapping is now **RESOLVED**: a node's roll-call identity is its SD
   calibration `node_id` looked up in the fixed roster (`config::kExpectedNodeIds`) via
   `rollCallReplyPlan()`; the `kNodeIndex=0` placeholder is removed and an un-provisioned/unrostered
   node stays silent (owner decision 2026-12-12) instead of masquerading as `PLT-FL`.
3. **ADS1220 multi-channel — RESOLVED (Rev B)** (see **Sampling architecture**): the DRDY falling edge
   is the sample clock on force nodes (timestamp + read in the interrupt). The 5-channel TENSION node
   runs each ADS1220 on its **own internal oscillator** (no shared clock — the Olimex BB-ADS1220 ties
   CLK to ground; pin 33 spare), with a **DRDY per device** on pins 15/23/24/25/28, each read and
   timestamped on its own edge, and a ≥ 50 % period read budget. Each channel's **measured rate** goes
   in the header and `adr2csv.py` resamples the channels onto one grid. A common external clock on pin
   33 survives only as an opt-in (`-D ADIS_ADS1220_SHARED_CLOCK`, inert by default). The internal-osc
   tolerance, the per-channel DRDY attach, and (for the opt-in) whether the ADS1220 needs a register
   bit to accept an external clock remain **UNVERIFIED** (datasheet question outstanding — not guessed,
   Rule 11). *(The Rev A shared-clock + channel-0 cross-check design, and `ADIS_ADS1220_INTERNAL_CLOCK`,
   are gone.)*
4. **GNSS velocity convention — RESOLVED.** The reference logs `vz = -vDown` (descent negative),
   matching the DropLab schema and this firmware. The host converter applies the same sign.
5. **Attitude / vz — RESOLVED (host-side).** Decided 2026-12-11: roll/pitch/yaw **and** vz are
   derived on the host converter, not fused on the node (keeps the sampling path lean per Rule 3,
   preserves the raw inputs). The reference computed vz on the node but its sensor feeds were TODO
   stubs; attitude was a zero-stub in both.
6. **Sensor libraries** — which libraries for ADXL375, ISM330DHCX, BMP390, NEO-M9N, RFM95W (each to
   be pinned, not guessed). `SdFat@2.3.1` is chosen for SD; the ADS1220 is driven register-level (no
   library) from the supplied datasheet detail.
7. **LoRa direction — RESOLVED:** an ADR **does transmit** — the 0xAE ping reply for the roll-call
   (`core/radio_link.h`), in a slot derived from its node-id — as well as receiving
   arm/trigger/sync/disarm. The RFM95W is on **SPI1** (its own bus, main-loop only); the sampled
   sensors keep **SPI** (sampling-interrupt only, once armed), so radio traffic never contends with
   the sample path.
8. **Pre/post-trigger windows — RESOLVED.** Set to the reference values 2026-12-11: `PRETRIGGER_S`
   3.0 s, `POSTTRIGGER_S` 12.0 s. The ISR→main ring is sized separately for write-latency only
   (`kRingSeconds`, 0.25 s). (RAM2-free impact on the 2000 Hz roles is documented in the size table.)
9. **node_id naming — DONE; SD calibration file format — DONE.** The 12-entry roll-call uses the
   reference scheme (`config::kExpectedNodeIds` = `PLT-FL/FR/RL/RR`, `LOAD-FL/FR/RL/RR`, `LOAD-CT`,
   `CANOPY`, `EXTRACT`, `TENSION`); a `static_assert` ties the count to the array. The `TENSION` box
   answers the roll-call with that one radio id but logs its sling legs as separate CSV node_ids
   (`SLING-L1..L4`, `SLING-APEX`) — channel row ids, not roll-call ids. The SD calibration file is now
   specified authoritatively in **`docs/calibration-file.md`** (matching the implemented
   `core/calibration.h` parser): one `CALIB.TXT` per card in the SD root; order-independent lines
   `node_id <box-roll-call-id>`, `zero <ch> <int32>`, `scale <ch> <kN_per_count>`, `#` comments;
   `kN = (raw − zero) × scale`; `node_id` is the box roll-call id (not a sling leg); channels are
   addressed by 0-based index (0..4); malformed recognised lines are rejected and skipped. The file
   carries **only** per-unit values (identity + load zero/scale); trigger thresholds/windows are
   **per-role build-time** in `config.h`, **not** SD-settable (an earlier "SD-overridable thresholds"
   note was inaccurate and is corrected in `config.h`, `verification-report.md` and `PROVENANCE.md`).
10. **Log file naming / rotation + tail recovery — RESOLVED.** Captures are named
    `<id>_<index>.BIN` (reference `<nodeId>_<...>` scheme; `<id>` = SD cal node_id
    else role name, sanitised/capped at 16; `<index>` = monotonic, EEPROM-persisted,
    zero-padded). The open probes past any existing index and uses `O_CREAT|O_EXCL`,
    so a wrap or EEPROM reset can **never** overwrite an older capture (the old
    `ADRLOG%02u` + `O_TRUNC` could). `LogWriter::finish()` calls `sink.truncate()`
    after the footer so a clean capture ends at the footer with no pre-allocated
    padding; a power loss skips `finish()`, and `tools/adr2csv.py` recovers that
    file by stopping at the unwritten tail and salvaging the intact records
    (assumes a freshly formatted card — see `docs/log-format.md` and
    `docs/hardware-day.md`). Host-tested: `test_log_naming`, `test_roundtrip.py`
    case 5. SdFat `truncate()` behaviour is source-confirmed but **not hardware-run**.
11. **Binary record format v1** — now specified in `docs/log-format.md` (512-byte header, fixed
    sample/trigger records, 48-byte footer, CRC-32). The field *set* is a reviewable design choice;
    confirm it matches what the DropLab analyser expects once the reference is restored.
12. **Timebase plumbing — PARTIAL.** The disciplined estimator + state machine is built and
    host-tested (`core/timebase.h`). The **beacon** feed is wired (node `Sync` handler →
    `g_time.onBeacon(tick, p.epoch)`, carrying the master's f64 UTC + fixed airtime latency). The
    **RTC-anchor honesty defect is fixed**: the boot path used to feed a fabricated `onRtc(tick, 0.0)`
    unconditionally, making a no-GNSS/no-beacon capture claim RTC-grade time (±1 s) for a 1970 epoch;
    it now goes through `anchorFromRtc()` (`core/time_anchor.h`), which feeds `onRtc()` only on a real
    `IRtc::readUtc()` reading and uses `NullRtc` (read fails) until the DS3231 driver exists, so the
    timebase keeps its honest "unknown" bound (host-tested, `test_time_anchor`). **Still open
    (hardware / datasheet-gated):** the PPS-edge capture ISR + the GNSS UTC-of-second it needs; the
    DS3231 driver (how it is set and read); whether UNLOCKED should periodically re-read the RTC
    (today's anchor is boot-only); and confirming the fixed radio-latency constant
    (`kBeaconRadioLatencyS`, currently airtime only — the TX/RX processing delay is not yet folded in).

## Definition of done (each feature)
Interfaces model the hardware; framework-free logic has host unit tests; `pio test -e native` is
green; every image builds with no warnings at `-Wall -Wextra` on project code; no network code; no
heap / `String` / blocking SD in the sampling path; all `UNVERIFIED` items listed; Australian English
in prose.
