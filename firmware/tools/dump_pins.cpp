// ADIS ADR firmware — tools/dump_pins.cpp (host helper for tools/test_pins.py)
//
// Prints, for each board, the Teensy pin the FIRMWARE assigns to every wiring
// net, taken straight from the compiled constants in include/board_pins.h. The
// test (tools/test_pins.py) derives the same nets' pins from the authoritative
// KiCad CSVs and fails on any mismatch, so this file is the bridge that states
// "the firmware believes net N is on pin <constant>". Each line is:
//
//     <board> <NET> <pin>
//
// board_pins.h is Arduino-free, so this builds with plain host g++ (no
// framework). It is NOT firmware — it is only read by the pin test.
//
// When a net's pin here disagrees with the CSV, fix board_pins.h (and the code
// that uses it), never this mapping — this mapping only names which constant
// the firmware uses for each net.

#include <cstdint>
#include <cstdio>

#include "board_pins.h"

using namespace adis::pins;

static void row(const char* board, const char* net, int pin) {
  std::printf("%s %s %d\n", board, net, pin);
}

int main() {
  // ---- ADR carrier (node) : ADR_carrier_connections.csv ----
  // GNSS serial crosses over: the module's TX lands on the Teensy RX pin, so
  // net GNSS_TX == kGnssRx and net GNSS_RX == kGnssTx.
  row("node", "GNSS_TX", kGnssRx);
  row("node", "GNSS_RX", kGnssTx);
  row("node", "LED_DRV", kStatusLed);
  row("node", "TRIG_IN", kTrigIn);
  row("node", "GNSS_PPS", kGnssPps);
  row("node", "ADXL_INT1", kHighGInt);
  row("node", "IMU_INT1", kImuInt);
  row("node", "CS_IMU", kImuCs);
  row("node", "CS_ADXL", kHighGCs);
  row("node", "SPI_MOSI", kSpiMosi);
  row("node", "SPI_MISO", kSpiMiso);
  row("node", "SPI_SCK", kSpiSck);
  row("node", "CS_LOAD", kLoadAdcCs[0]);
  row("node", "CS_LOAD2", kLoadAdcCs[1]);
  row("node", "CS_LOAD3", kLoadAdcCs[2]);
  row("node", "CS_LOAD4", kLoadAdcCs[3]);
  row("node", "CS_LOAD5", kLoadAdcCs[4]);
  row("node", "LOAD_DRDY", kLoadAdcDrdy[0]);
  row("node", "LOAD_DRDY2", kLoadAdcDrdy[1]);
  row("node", "LOAD_DRDY3", kLoadAdcDrdy[2]);
  row("node", "LOAD_DRDY4", kLoadAdcDrdy[3]);
  row("node", "LOAD_DRDY5", kLoadAdcDrdy[4]);
  row("node", "I2C_SDA", kI2cSda);
  row("node", "I2C_SCL", kI2cScl);
  row("node", "VBAT_SENSE", kBatterySense);
  row("node", "SPI1_MOSI", kRadioMosi1);
  row("node", "SPI1_SCK", kRadioSck1);
  row("node", "SPI1_MISO", kRadioMiso1);
  row("node", "ADC_CLK", kLoadAdcClkOut);
  row("node", "LORA_RST", kRadioRst);
  row("node", "LORA_INT", kRadioInt);
  row("node", "CS_LORA", kRadioCs);

  // ---- Sync Master : SyncMaster_connections.csv ----
  row("master", "GNSS_TX", kGnssRx);
  row("master", "GNSS_RX", kGnssTx);
  row("master", "BTN_ARM", master::kArmButton);
  row("master", "BTN_TRIG", master::kTriggerButton);
  row("master", "LED_DRV", master::kStatusLed);
  row("master", "GNSS_PPS", kGnssPps);
  row("master", "TRIG_MCU", master::kTriggerOut);
  // The Sync Master's RFM95W is on the PRIMARY SPI bus (not SPI1 like the node).
  row("master", "SPI_MOSI", master::kRadioMosi);
  row("master", "SPI_MISO", master::kRadioMiso);
  row("master", "SPI_SCK", master::kRadioSck);
  row("master", "I2C_SDA", kI2cSda);
  row("master", "I2C_SCL", kI2cScl);
  row("master", "VBAT_SENSE", kBatterySense);
  row("master", "LORA_RST", kRadioRst);
  row("master", "LORA_INT", kRadioInt);
  row("master", "CS_LORA", kRadioCs);
  return 0;
}
