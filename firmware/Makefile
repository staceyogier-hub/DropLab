# ADIS ADR firmware — convenience targets
#
#   make build-all   build all five Teensy firmware images
#   make test        run host unit tests AND the host round-trip integration test
#   make test-unit   run host Unity unit tests only (native env)
#   make roundtrip   build the capture generator and run the adr2csv round-trip
#   make resample    adr2csv uniform-resample + measured-rate test (2% fast/slow)
#   make pins        cross-check every firmware pin vs the KiCad connection CSVs
#                    (Rev A connection lists AND the Rev B teensy pinmap)
#   make report-selftest  run the bench report (tools/adr_report.py) self-test
#   make demo        produce a sample 5 s / 5-channel TENSION CSV (demo/)
#   make size        build and print flash/RAM usage per firmware image
#   make clean       remove build artefacts
#
# Requires PlatformIO Core and a host C++17 compiler on PATH.

PIO ?= pio
PY  ?= python3
CXX ?= g++
DEMO_DIR ?= demo

.PHONY: build-all test test-unit roundtrip resample endtoend pins report-selftest demo size clean

build-all:
	$(PIO) run

# The full test gate: Unity host suites, the firmware->adr2csv round-trip, the
# uniform-resample / measured-rate test, the per-role end-to-end "what is
# sampled is what comes out" test, the pin-vs-CSV cross-check, and the bench
# report self-test.
test: test-unit roundtrip resample endtoend pins report-selftest

test-unit:
	$(PIO) test -e native

roundtrip:
	$(PY) tools/test_roundtrip.py

resample:
	$(PY) tools/test_resample.py

# Per-role end-to-end: feed known waveforms through the REAL sampling/ring/
# trigger/log path, convert with adr2csv, and verify each channel comes out in
# the right column/sign/units, the step lands at 2.000 s, calibration provenance
# travels with the file, and the fault paths (overrun/power-cut/corrupt/card-full)
# behave. Builds tools/make_waveform_capture.cpp per role internally.
endtoend:
	$(PY) tools/test_end_to_end.py

# Rev A connection-list cross-check (node + master), the Rev B pinmap gate (node
# vs hardware/ADR_RevB_teensy_pinmap.csv), and the ADS1220 clock-pin gate (the
# default build must leave pin 33 undriven): any failing fails the build.
pins:
	$(PY) tools/test_pins.py
	$(PY) tools/test_pins_revb.py
	$(PY) tools/test_ads1220_clock.py

report-selftest:
	$(PY) tools/adr_report.py --selftest

# Build the generator against the real firmware log code and emit a demo CSV.
demo:
	@mkdir -p $(DEMO_DIR)
	$(CXX) -std=gnu++17 -O2 -Iinclude src/core/log_format.cpp src/core/log_writer.cpp \
	    tools/make_capture.cpp -o $(DEMO_DIR)/make_capture
	$(DEMO_DIR)/make_capture $(DEMO_DIR)/tension_demo.bin $(DEMO_DIR)/tension_demo.expected
	$(PY) tools/adr2csv.py $(DEMO_DIR)/tension_demo.bin -o $(DEMO_DIR)/tension_demo.csv
	@echo "wrote $(DEMO_DIR)/tension_demo.csv"

# Build everything and surface just the per-environment size lines.
size:
	$(PIO) run 2>&1 | grep -E "Processing |Memory Usage|FLASH:|RAM1:|RAM2:|Flash:|RAM:"

clean:
	$(PIO) run --target clean
	-$(PIO) test -e native --target clean
	-rm -rf $(DEMO_DIR)
