# ADR Firmware — ADIS Airdrop Data Recorder (reference)

Reference firmware for an ADIS node (ADR) built on a **Teensy 4.1**. It captures
synchronised multi-sensor airdrop data to a removable full-size SD card in the
**DropLab CSV schema**, so a card pulled from a node imports straight into the
DropLab analyser.

## Files
| File | Purpose |
|------|---------|
| `ADR_Firmware.ino` | Main sketch: state machine, sampling loop, PPS time discipline, LoRa sync, SD logging, USB-C console |
| `config.h` | All node/site tuning: node ID, role, sample rates, pins, thresholds, calibration |
| `RingBuffer.h` | Pre-trigger ring buffer so the pre-impact build-up is never lost |

## What is complete vs. what you fit
**Complete:** state machine (IDLE→ARMED→LOGGING→POST), pre-trigger ring buffer
and flush, GNSS-PPS clock discipline, wireless ARM/TRIGGER/SYNC handling, the
CSV writer (exact DropLab columns), vz fusion (GNSS preferred, baro fallback),
and a USB-C serial console (`help`, `status`, `id <NAME>`, `arm`, `disarm`,
`mark`, `offload`).

**You fit:** the sensor reads are wrapped in small shims — `readHighG`,
`readImu`, `readBaro`, `readGnss`, `readLoadLink`, `loraPoll` — each marked
`// TODO`. Drop in the library for the breakout you actually use.

## Suggested libraries
ADXL375 (high-g) · ISM330DHCX or ICM-20948 (IMU) · BMP390 (baro) ·
u-blox GNSS (NEO-M9N/ZED-F9) · ADS1232/HX711 (load cell) · RadioHead RH_RF95
(LoRa) · SdFat (bundled with Teensyduino).

## Roles
Set `ADR_ROLE` in `config.h`: `ROLE_STRUCT` (corners / centre-top — high-g +
IMU + baro + GNSS), `ROLE_CANOPY` or `ROLE_EXTRACT` (load-link force channel +
light IMU).

## Production note
For the high-g channel, log **binary** (`LOG_AS_CSV 0`) and convert to the CSV
schema offline — per-sample text formatting will not keep up at full rate. CSV
is the default only so output drops straight into DropLab for bring-up.

## Change note 0.9.1 (10 Dec 26)

- Load channel moved to a high-rate SPI bridge ADC (TI ADS1220, turbo mode, 2 kSPS, single 3.3 V supply). The earlier ADS1232/HX711 option is too slow for shock loads.
- Force nodes (CANOPY, EXTRACT, TENSION) log at 2 kHz; use binary logging at this rate.
- New TENSION role for sling shock-load measurement (up to five bridge channels: four sling legs and the apex, one ADS1220 each).
- Tension added as a trigger source (`TRIG_KN_THRESHOLD`).
- Pin fixes: status LED to pin 2 (13 is SPI SCK); battery sense to A8 / pin 22 (A0 is pin 14).
- The bridge ADC driver and multi-channel row format are still to be written and proven on hardware.
- ROLE_CAMSYNC defined for the imaging line (GNSS in, timecode audio and LED strobe out). Not implemented; see firmware Prompt 6A.
