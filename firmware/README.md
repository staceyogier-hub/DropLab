# ADIS ADR Firmware

Firmware for the ADIS Airdrop Data Recorder (ADR) node and Sync Master — Teensy 4.1, PlatformIO,
Arduino framework. It samples motion/load sensors through an airdrop or external-lift event, stamps
each sample on a common UTC timebase, and logs a compact binary stream to SD for conversion into the
DropLab CSV schema.

See **[CLAUDE.md](./CLAUDE.md)** for the full rules, hardware map, node roles, folder layout, memory
budget and open questions. This README is just the quick start.

## Prerequisites
- [PlatformIO Core](https://docs.platformio.org/en/latest/core/) (`pip install platformio`).
- For flashing: a Teensy 4.1 (PlatformIO installs the toolchain on first Teensy build).

## Quick start
```bash
# From this directory (firmware/):

make test         # host unit tests (native env, no hardware)
make build-all    # build all five firmware images
make size         # build and print flash/RAM usage per image
make clean

# Or drive PlatformIO directly — one image per node role (role via build flag):
pio run -e adr_struct      # STRUCT  500 Hz
pio run -e adr_canopy      # CANOPY  2000 Hz
pio run -e adr_extract     # EXTRACT 2000 Hz
pio run -e adr_tension     # TENSION 2000 Hz (up to 5 load links)
pio run -e syncmaster      # Sync Master
pio run -e adr_struct -t upload   # flash a connected Teensy (hardware only)
pio test -e native                # run the Unity host tests
```

Each node role is a separate firmware image selected at compile time — there is no runtime role
switch. Per-unit calibration is read from a text file on the SD card keyed by node ID, so one image
serves every unit of a role. External libraries are pinned to exact versions in `platformio.ini`.

## Status
Scaffold / project skeleton. The framework-free core (ring buffer with overrun counting, UTC
time-sync discipline, trigger engine, binary log framing + CRC) is implemented and host-unit-tested
(24/24); the HAL interfaces, fakes and a real SdFat log-sink driver are in place; all five Teensy
images build with no warnings at `-Wall -Wextra`. **Sensor drivers, the sampling ISR cadence and the
fixed sync-packet layout are not written yet** — they depend on the restored reference files and
datasheets (see the open-questions list in CLAUDE.md), and nothing hardware-specific is invented.

## Offline / safety posture
No network code of any kind: no Wi-Fi, Bluetooth, Ethernet, USB networking or cloud calls. The only
radio is the 915 MHz LoRa **control** link (arm / trigger / sync / ping); sensor data is never
transmitted. All signals are 3.3 V — the Teensy 4.1 is **not** 5 V tolerant.
