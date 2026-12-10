# ADIS ADR firmware — convenience targets
#
#   make build-all   build all five Teensy firmware images
#   make test        run host unit tests (native env)
#   make size        build and print flash/RAM usage per firmware image
#   make clean       remove build artefacts
#
# Requires PlatformIO Core on PATH (`pip install platformio`).

PIO ?= pio

.PHONY: build-all test size clean

build-all:
	$(PIO) run

test:
	$(PIO) test -e native

# Build everything and surface just the per-environment size lines.
size:
	$(PIO) run 2>&1 | grep -E "Processing |Memory Usage|FLASH:|RAM1:|RAM2:|Flash:|RAM:"

clean:
	$(PIO) run --target clean
	-$(PIO) test -e native --target clean
