# ADIS ADR — Component Datasheet Pack

A sourcing reference for every major component in the ADR node and Sync Master: the
canonical manufacturer datasheet, the key electrical/interface facts, and — for the
eight parts the firmware actually drives — the register/command detail a driver
needs. This is the **real** component documentation (Rule 1 of the datasheet brief:
source genuine manufacturer datasheets, never fabricate one).

> **Method & honesty note.** Every value below was extracted from the actual
> manufacturer datasheet text, not from memory, and each part lists the document and
> revision it came from. Two Analog Devices documents (ADXL375, DS3231) could not be
> fetched directly — analog.com actively blocks automated egress (503/reset, bot
> protection, **not** a missing file) — so the canonical analog.com URL is given and
> the values were read from a **verbatim hosted copy of the same revision** (noted
> per part). The SX1276/RFM95W values were read from the genuine HopeRF and Semtech
> documents hosted on SparkFun's CDN. A **NOT FOUND** list at the end records every
> value that could not be confirmed from a primary source — those are gaps to close,
> not guesses.
>
> **[DRIVER]** marks the eight parts the firmware configures over a bus; their
> register tables are the datasheet‑derived detail behind the firmware's
> `core/ads1220.h` et al. These register values remain **UNVERIFIED on hardware**
> (firmware Rule 11) — they are correct per the datasheet but have not been read back
> from a real device.

---

## 1. PJRC Teensy 4.1 (MCU board) + NXP i.MX RT1062

**Board:** PJRC Teensy 4.1. **MCU:** NXP i.MX RT1062, marking **MIMXRT1062DVJ6B**
(boards after July 2021), Arm Cortex‑M7 @ 600 MHz.

Sources (retrieved):
- PJRC product — https://www.pjrc.com/store/teensy41.html
- PJRC tech specs — https://www.pjrc.com/teensy/techspecs.html
- NXP i.MX RT1060 consumer data sheet, **IMXRT1060CEC Rev. 4, 04/2024** (covers
  MIMXRT1062) — https://www.nxp.com/docs/en/nxp/data-sheets/IMXRT1060CEC.pdf

Board (PJRC):
- Flash **8 MB (7936 KB)**; RAM **1 MB (1024 KB)**.
- microSD: **built‑in socket, native 4‑bit SDIO**.
- VIN: store says **5 V may be applied to VIN** when USB is not used; explicit min/max
  **NOT FOUND** officially.
- Current @600 MHz: PJRC's "~100 mA" names **Teensy 4.0**; no separate official 4.1
  figure (see NOT FOUND).
- Dimensions **2.4 × 0.7 in** (shares the Teensy 3.6 footprint; metric ≈60.96 ×
  17.78 mm from distributor listings, not an official PJRC metric page).

MCU (IMXRT1060CEC Rev. 4):
- Core **Arm Cortex‑M7, 600 MHz**; on‑chip **1 MB RAM** (512 KB configurable FlexRAM
  + 512 KB OCRAM).
- Supply (Table 10): core VDD_SOC **1.25–1.3 V** for 600 MHz; I/O banks 3.3 V; on‑chip
  DCDC 3.3 V in → 0.9–1.3 V out.
- Current (Table 13, on DCDC_IN 3.3 V): system idle **4.04 mA**, low‑power idle
  1.11 mA, suspend 0.19 mA — no single "600 MHz active run" point spec.
- Package **196‑MAPBGA**; DVJ (Teensy 4.1) = **12 × 12 mm, 0.8 mm pitch**.
- Temperature: commercial **0 to +95 °C** junction (DVJ6A/B).
- Interfaces: 2× uSDHC (SD/SDIO 3.0, up to 100 MB/s), 2× FlexSPI, LPSPI.

*(Relevance: the 0.8 mm‑pitch BGA and the custom‑board firmware port are the crux of
the Option B cost analysis in `04-production-and-cost.md §2`.)*

---

## 2. Analog Devices ADXL375 — ±200 g accelerometer **[DRIVER]**

ADXL375, **Rev. B** datasheet. Canonical: https://www.analog.com/en/products/adxl375.html
→ https://www.analog.com/media/en/technical-documentation/data-sheets/adxl375.pdf
*(analog.com blocked the proxy; Rev. B content read from a hosted copy of the same
document.)*

- Supply **VS 2.0/2.5/3.6 V**; VDD I/O 1.7 V–VS.
- Current (measurement) **145 µA** @ ODR ≥100 Hz; standby 0.1 µA.
- **SPI (3‑/4‑wire) + I²C**; **SPI max fSCLK 5 MHz**; I²C address **0x53** (ALT low) /
  0x1D (high).
- **DEVID = 0xE5** at reg 0x00.
- Range **±200 g**; sensitivity **20.5 LSB/g** (~49 mg/LSB).
- Package **14‑lead LGA 3 × 5 × 1 mm**; temperature **−40 to +85 °C**.

Register map (Table 15):

| Addr | Name | Reset | Function |
|------|------|-------|----------|
| 0x00 | DEVID | 0xE5 | fixed device ID |
| 0x2C | BW_RATE | 0x0A | rate [D3:D0] + LOW_POWER (D4) |
| 0x2D | POWER_CTL | 0x00 | **Measure (D3)** standby↔measurement; Sleep (D2) |
| 0x31 | DATA_FORMAT | 0x00 | **SPI (D6): 1=3‑wire, 0=4‑wire**; Justify (D2); SELF_TEST (D7) |
| 0x32–0x37 | DATAX0..DATAZ1 | 0x00 | X/Y/Z, 16‑bit two's‑complement, little‑endian |
| 0x38 | FIFO_CTL | 0x00 | FIFO_MODE [D7:D6], samples [D4:D0] |
| 0x39 | FIFO_STATUS | 0x00 | entries [D5:D0], FIFO_TRIG (D7) |

Startup: read DEVID (0xE5) → set BW_RATE → set FIFO_CTL → set Measure bit; read data
as a 6‑byte burst.

---

## 3. STMicroelectronics ISM330DHCX — 6‑axis IMU **[DRIVER]**

ISM330DHCX, **DS13012 Rev 7, Nov 2020**. https://www.st.com/resource/en/datasheet/ism330dhcx.pdf

- Supply **Vdd / Vddio 1.71–3.6 V**.
- Current (accel+gyro high‑performance) **1.2 mA** typ; power‑down 3 µA.
- **SPI (3‑/4‑wire) + I²C + MIPI I3C**; **SPI max 10 MHz**.
- **WHO_AM_I (0Fh) = 6Bh**.
- Package **LGA‑14L 2.5 × 3.0 × 0.83 mm**; temperature **−40 to +105 °C**.

Registers:

| Addr | Name | Reset | Configures |
|------|------|-------|------------|
| 0Fh | WHO_AM_I | 6Bh | ID check |
| 10h | CTRL1_XL | 00h | accel ODR_XL[3:0] + FS_XL (00=±2g,01=±16g,10=±4g,11=±8g) + LPF2 |
| 11h | CTRL2_G | 00h | gyro ODR_G[3:0] + FS_G (00=250,01=500,10=1000,11=2000 dps) |
| 12h | CTRL3_C | 04h | BDU, IF_INC, SIM (3‑wire), BOOT, SW_RESET, PP_OD |
| 20h/21h | OUT_TEMP_L/H | — | temperature 16‑bit |
| 22h–27h | OUTX..OUTZ_G | — | gyro X/Y/Z 16‑bit two's‑comp |
| 28h–2Dh | OUTX..OUTZ_A | — | accel X/Y/Z 16‑bit two's‑comp |

Set IF_INC=1 for multi‑byte auto‑increment reads; leave power‑down by writing a
non‑zero ODR.

---

## 4. Bosch Sensortec BMP390 — barometric pressure sensor **[DRIVER]**

BMP390, **BST‑BMP390‑DS002‑07 Rev 1.7, 03/2021**. https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bmp390-ds002.pdf

- Supply **VDD 1.65–3.6 V**; VDDIO 1.2–3.6 V.
- Current **3.2 µA @ 1 Hz**; sleep 1.4 µA.
- **I²C ≤3.4 MHz** and **SPI (3‑/4‑wire) ≤10 MHz**.
- Package **10‑pin LGA 2.0 × 2.0 × 0.75 mm**; **−40 to +85 °C**, 300–1250 hPa.

Driver:
- **CHIP_ID reg 0x00 = 0x60**.
- I²C address **0x76 (SDO=GND) / 0x77 (SDO=VDDIO)** — SDO must not float.
- **PRESS 0x04–0x06** (24‑bit), **TEMP 0x07–0x09** (24‑bit), LSB‑first.
- Compensation: read factory trimming coefficients (NVM_PAR_T1..T3, P1..P11) from the
  calibration block **0x31–0x45**; compute **compensated temperature first** (it feeds
  the pressure formula). Reference implementations are in the datasheet appendix.

---

## 5. u‑blox NEO‑M9N — GNSS module

NEO‑M9N‑00B. Data sheet **UBX‑19014285 R08** — https://content.u-blox.com/sites/default/files/NEO-M9N-00B_DataSheet_UBX-19014285.pdf ·
Integration manual **UBX‑19014286 R10** — https://www.u-blox.com/sites/default/files/NEO-M9N_Integrationmanual_UBX-19014286.pdf

- **Default UART 38400 8N1** (matches the firmware's `Serial1 @ 38400`).
- **PPS on the TIMEPULSE pin** (4 mA drive) — the firmware's PPS discipline source.
- Protocols **UBX, NMEA, RTCM 3.3**.
- Supply **VCC 2.7/3.0/3.6 V**; V_BCKP 1.65–3.6 V.
- Current: acquisition **50 mA**, tracking 21–36 mA, peak 100 mA.
- Interfaces UART1 / I²C / SPI / USB; **D_SEL** pin picks UART+I²C (open/VCC) vs SPI
  (GND).
- **−40 to +85 °C**; package 12.2 × 16.0 mm LCC.

---

## 6. HopeRF RFM95W (Semtech SX1276) — 915 MHz LoRa transceiver **[DRIVER]**

RFM95W module (contains Semtech SX1276). HopeRF "RFM95/96/97/98(W) V1.0" and Semtech
SX1276 (values identical across both). HopeRF product: https://www.hoperf.com/modules/lora/RFM95W.html ·
Semtech product (current Rev 7): https://www.semtech.com/products/wireless-rf/lora-transceivers/sx1276
*(register/electrical values read from the genuine HopeRF and Semtech documents on
SparkFun's CDN; the Semtech copy is an earlier revision — register addresses are
stable.)*

- **TX @ +20 dBm (PA_BOOST): 120 mA** typ; +17 dBm 87 mA; **RX ~11.5 mA**.
- Supply **1.8–3.7 V**; **+20 dBm needs 2.4–3.7 V and ≤1 % duty cycle**.
- **915 MHz supported** (RFM95W 868/915; SX1276 synth 862–1020 MHz); FXOSC 32 MHz,
  FSTEP ≈ 61.035 Hz.
- **4‑wire SPI ≤10 MHz**; SF 6–12, BW 7.8–500 kHz, sensitivity to −148 dBm.
- Module 16 × 16 mm, **−20 to +70 °C** (SX1276 die −40 to +85 °C).

Key LoRa‑mode registers:

| Addr | Name | Reset | Use |
|------|------|-------|-----|
| 0x01 | RegOpMode | 0x01 | **bit7 LongRangeMode: 1=LoRa** (switch only in Sleep); mode [2:0] |
| 0x06–0x08 | RegFrf Msb/Mid/Lsb | 0x6C/80/00 | carrier = Fxosc·value/2¹⁹; write Lsb last |
| 0x09 | RegPaConfig | 0x4F | **bit7 PaSelect: 1=PA_BOOST**; MaxPower[6:4]; OutputPower[3:0] |
| 0x4D | RegPaDac | 0x84 | **write 0x87 to enable +20 dBm** on PA_BOOST |
| 0x1D | RegModemConfig1 | 0x00 | Bandwidth[7:4], CodingRate[3:1], ImplicitHeader |
| 0x1E | RegModemConfig2 | 0x00 | SpreadingFactor[7:4], RxPayloadCrcOn |

The **+20 dBm / PA_BOOST / RegPaDac=0x87** path is exactly the unwritten driver step
the firmware flags UNVERIFIED for `kLoraTxPowerDbm = 20`.

---

## 7. Analog Devices DS3231SN — TCXO RTC **[DRIVER]**

DS3231 (variant DS3231SN, industrial), **Rev 10**. Canonical: https://www.analog.com/en/products/ds3231.html
→ https://www.analog.com/media/en/technical-documentation/data-sheets/DS3231.pdf
*(analog.com blocked the proxy; Rev‑10 content read from a hosted copy.)*

- Supply **VCC 2.3/3.3/5.5 V**; VBAT 2.3/3.0/5.5 V.
- **Accuracy ±2 ppm (0–40 °C), ±3.5 ppm (−40 to +85 °C)**.
- **DS3231SN = industrial −40 to +85 °C** (DS3231S = 0 to +70 °C); 16‑pin 300‑mil SO.
- **I²C address 0x68**.

Driver:
- **OSF = bit 7 of Status register 0Fh** — logic 1 means the oscillator stopped
  (power loss without battery); software clears it and treats the time as invalid.
  *(This is the honest "is the RTC time trustworthy?" check behind the firmware's
  OQ#12 RTC‑anchor gate — a DS3231 driver that respects OSF is what lets
  `anchorFromRtc()` feed a real reading.)*
- Registers 00h–12h: 00h seconds … 06h year, 0Eh Control (EOSC/BBSQW/CONV/RS/INTCN/
  alarms), 0Fh Status (OSF/EN32kHz/BSY/alarms), 10h Aging, 11h–12h Temperature; time
  fields BCD.

---

## 8. Texas Instruments ADS1220 — 24‑bit ΔΣ ADC **[DRIVER]**

ADS1220, **SBAS501D** (May 2013, rev. 2026). https://www.ti.com/lit/pdf/SBAS501

- Supply **2.3–5.5 V**; PGA 1–128; up to **2 kSPS**.
- Current (normal) analog **340 µA** typ; +190 µA with IDACs.
- **SPI mode 1 (CPOL=0, CPHA=1)** — matches the firmware's "SPI mode 1" note.
- Package VQFN‑16 3.5 × 3.5 mm or TSSOP‑16; **−40 to +125 °C**.

Four config registers:

| Reg | Fields | Controls |
|-----|--------|----------|
| 00h | MUX[3:0], GAIN[2:0], PGA_BYPASS | input mux, PGA gain, bypass |
| 01h | DR[2:0], MODE[1:0], CM, TS, BCS | data rate, conv mode, continuous, temp sensor, burnout |
| 02h | VREF[1:0], 50/60[1:0], PSW, IDAC[2:0] | reference, line‑freq reject, low‑side switch, IDAC |
| 03h | I1MUX[2:0], I2MUX[2:0], DRDYM | IDAC routing, data‑ready on DOUT/DRDY |

Commands: RESET `0000 011x`, START/SYNC `0000 100x`, POWERDOWN `0000 001x`, RDATA
`0001 xxxx`, RREG `0010 rrnn`, WREG `0100 rrnn`. After RESET wait ≥(50 µs + 32·tCLK)
— the firmware's 500 µs RESET→WREG delay sits comfortably above this. Data is **24‑bit
two's‑complement, MSB first**.

*(The firmware's host‑pinned register values — Reg0 0x0E, Reg1 0xD4, Reg2 0x40,
Reg3 0x00 — map onto these fields; they are datasheet‑derived and read back in
`begin()`, but remain UNVERIFIED until confirmed on a real device.)*

**Clock source (Rev B).** The ADS1220 runs from an **external clock on the CLK pin
when one is applied, or its on‑chip oscillator when CLK is tied low**. The Rev B
load breakout (**Olimex BB‑ADS1220**) ties CLK to ground, so every device runs on
its **internal oscillator** — the firmware does **not** drive an external clock
(Teensy pin 33 is spare). Each channel therefore free‑runs at a slightly different
rate; the node records each channel's **measured** rate and the host converter
resamples to one grid. The internal‑oscillator frequency tolerance is a datasheet
figure to confirm against SBAS501D on first silicon (**UNVERIFIED**; the firmware
works to a nominal ~±2 %).

---

## 9. Solomon Systech SSD1306 — 128×64 OLED controller (Sync Master display)

SSD1306, **Rev 1.1, Apr 2008** (Solomon Systech hosts no public PDF; read from a
hosted copy). Product: https://www.solomon-systech.com/product/ssd1306/

- **128 × 64** OLED driver+controller; 256‑step contrast; built‑in RAM + charge pump.
- Supply **VDD 1.65–3.3 V (logic)**; **VCC 7–15 V (panel)**.
- Interfaces 6800/8080 parallel, 4‑/3‑wire SPI, I²C; **I²C address 0x3C / 0x3D** (SA0).
- **−40 to +85 °C**.

---

## Commodity parts (verify against the exact part used)

- **microSD** — SD Association spec, not a single‑vendor datasheet. **3.3 V**
  signaling (UHS‑I adds 1.8 V mode); 1‑/4‑bit SDIO + legacy SPI. On Teensy 4.1 it runs
  native 4‑bit SDIO. Industrial (pSLC) vs consumer is a reliability/cost choice — see
  `04-production-and-cost.md`.
- **18650 Li‑ion cell** — nominal **3.6–3.7 V**, charge max **4.2 V**, discharge cutoff
  ~2.5–3.0 V, ~2000–3500 mAh. Exact figures per the specific cell (Samsung/LG/
  Panasonic) datasheet; its **UN 38.3** summary is a compliance input (see
  `04-production-and-cost.md §7`).

---

## NOT FOUND / unverified (gaps to close, not guesses)

- **Teensy 4.1 VIN min/max** — PJRC states only that 5 V may be applied; no official
  range.
- **Teensy 4.1 current @600 MHz** — PJRC's "~100 mA" is a Teensy **4.0** figure; no
  official 4.1 value.
- **Teensy 4.1 operating temperature** — not specified by PJRC; limited by the
  commercial‑grade RT1062 (**0 to +95 °C** junction).
- **Teensy 4.1 metric dimensions** — not on an official PJRC metric page; ≈60.96 ×
  17.78 mm is from distributor listings.
- **ADXL375, DS3231** — not retrievable directly from analog.com (proxy blocked,
  503/reset — not a 404); values read from verbatim hosted copies of the same
  revisions. Confirm against analog.com when reachable.
- **SX1276/RFM95W** — read from genuine HopeRF/Semtech documents on SparkFun's CDN;
  the Semtech copy is an earlier revision (register addresses stable). Confirm against
  Semtech Rev 7.

---
*Register values for the eight DRIVER parts are datasheet‑correct but remain
UNVERIFIED until read back on real hardware (firmware Rule 11,
`docs/verification-report.md`). Source URLs are given for independent checking;
component datasheets are not reproduced here — this pack points to them.*
