// Spectrum / regulatory sanity for the LoRa control link (config.h +
// core/lora_airtime.h). This is a CONFIG GUARD, not a legal determination: it
// recomputes EIRP, PSD, time-on-air and beacon duty from the configured values
// and fails if they stray past the Australian LIPD class-licence ceilings for
// the 915-928 MHz digital-modulation rows, so a casual bump to TX power /
// antenna gain / bandwidth cannot silently push the link out of the envelope.
// It also prints the spectrum table (item 6) and checks the node's beacon
// latency equals the packet airtime (item 7).
//
// ACMA LIPD 915-928 MHz, digital-modulation transmitter (the row LoRa falls
// under): EIRP <= 1 W (30 dBm) AND mean power <= 25 mW in any 3 kHz (PSD). These
// limits are entered as test constants and marked UNCONFIRMED - ACMA LIPD; they
// MUST be checked against the current determination before transmitting.
#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "config.h"
#include "core/lora_airtime.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// --- ACMA LIPD ceilings (UNCONFIRMED - ACMA LIPD) ---
static constexpr double kAcmaEirpMaxDbm = 30.0;        // 1 W EIRP
static constexpr double kAcmaPsdMaxMwPer3kHz = 25.0;   // 25 mW / 3 kHz
static constexpr double kBandLowHz = 915.0e6;
static constexpr double kBandHighHz = 928.0e6;

static double dbmToMw(double dbm) { return std::pow(10.0, dbm / 10.0); }

void test_spectrum_table_within_acma_digital_modulation_limits() {
  const double freq = static_cast<double>(config::kLoraFrequencyHz);
  const double bw = static_cast<double>(config::kLoraBandwidthHz);
  const double pout_dbm = static_cast<double>(config::kLoraTxPowerDbm);
  const double gain_dbi = static_cast<double>(config::kLoraAntennaGainDbi);
  const double cable_db = static_cast<double>(config::kLoraCableLossDb);

  // EIRP = conducted power + antenna gain - feed loss.
  const double eirp_dbm = pout_dbm + gain_dbi - cable_db;
  const double eirp_mw = dbmToMw(eirp_dbm);

  // Occupied bandwidth ~= the LoRa signal bandwidth (the chirp fills it). Mean
  // power in any 3 kHz, assuming the energy is spread uniformly across the
  // occupied bandwidth (time-averaged over the chirp), is EIRP * 3kHz / BW.
  const double psd_mw_3k = eirp_mw * (3000.0 / bw);

  // Time-on-air and 1 Hz beacon duty, from the firmware's own formula.
  const double toa_cmd_ms = config::kLoraAirtimeMs;          // 14-byte command
  const double toa_reply_ms = lora::timeOnAirMs(
      config::kLoraSpreadingFactor, bw, config::kLoraCodingRateDenom,
      /*payload=*/22, config::kLoraPreambleSymbols, config::kLoraExplicitHeader,
      config::kLoraCrcOn, config::kLoraLowDataRateOpt);
  const double beacon_duty_pct = (toa_cmd_ms / 1000.0) * 100.0;  // 1 beacon / s

  // Occupied band edges at the configured centre.
  const double occ_low = freq - bw / 2.0;
  const double occ_high = freq + bw / 2.0;

  std::printf("\n=== configured LoRa spectrum ===\n");
  std::printf("  freq            = %.3f MHz\n", freq / 1e6);
  std::printf("  bandwidth       = %.0f kHz\n", bw / 1e3);
  std::printf("  spreading       = SF%u\n", (unsigned)config::kLoraSpreadingFactor);
  std::printf("  coding rate     = 4/%u\n", (unsigned)config::kLoraCodingRateDenom);
  std::printf("  TX power (cond) = %.1f dBm (%.2f mW)\n", pout_dbm, dbmToMw(pout_dbm));
  std::printf("  antenna gain    = %.1f dBi, cable loss = %.1f dB\n", gain_dbi, cable_db);
  std::printf("  EIRP            = %.2f dBm (%.2f mW)   [limit %.0f dBm / 1 W]\n",
              eirp_dbm, eirp_mw, kAcmaEirpMaxDbm);
  std::printf("  PSD             = %.4f mW/3kHz        [limit %.0f mW/3kHz]\n",
              psd_mw_3k, kAcmaPsdMaxMwPer3kHz);
  std::printf("  occupied band   = %.3f .. %.3f MHz    [band 915..928]\n",
              occ_low / 1e6, occ_high / 1e6);
  std::printf("  time-on-air     = %.3f ms (14B cmd), %.3f ms (22B reply)\n",
              toa_cmd_ms, toa_reply_ms);
  std::printf("  beacon duty     = %.4f %% at 1 Hz (self-imposed cap %u %%; ACMA\n",
              beacon_duty_pct, (unsigned)config::kLoraDutyCyclePercent);
  std::printf("                    915-928 digital-mod sets NO duty limit)\n");

  // --- the guards ---
  TEST_ASSERT_TRUE_MESSAGE(eirp_dbm <= kAcmaEirpMaxDbm, "EIRP exceeds 1 W");
  TEST_ASSERT_TRUE_MESSAGE(eirp_mw <= dbmToMw(kAcmaEirpMaxDbm), "EIRP mW exceeds 1 W");
  TEST_ASSERT_TRUE_MESSAGE(psd_mw_3k <= kAcmaPsdMaxMwPer3kHz, "PSD exceeds 25 mW/3kHz");
  TEST_ASSERT_TRUE_MESSAGE(occ_low >= kBandLowHz, "occupied band below 915 MHz");
  TEST_ASSERT_TRUE_MESSAGE(occ_high <= kBandHighHz, "occupied band above 928 MHz");

  // Anchor the computed figures for the 500 kHz default so a regression is
  // obvious (these match docs/radio-protocol.md).
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 11.584f, static_cast<float>(toa_cmd_ms));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 14.144f, static_cast<float>(toa_reply_ms));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.1584f, static_cast<float>(beacon_duty_pct));
}

// --- item 7: the node subtracts EXACTLY the packet airtime as beacon latency --
void test_beacon_latency_equals_airtime() {
  // The constant the node subtracts on receive is defined as the packet airtime.
  TEST_ASSERT_EQUAL_DOUBLE(config::kLoraAirtimeS, config::kBeaconRadioLatencyS);
  // ...and that airtime is the Semtech formula at the CONFIGURED parameters for a
  // 14-byte SYNC beacon (so the two move together if the bandwidth changes).
  const double toa_s = lora::timeOnAirMs(
      config::kLoraSpreadingFactor, static_cast<double>(config::kLoraBandwidthHz),
      config::kLoraCodingRateDenom, 14, config::kLoraPreambleSymbols,
      config::kLoraExplicitHeader, config::kLoraCrcOn,
      config::kLoraLowDataRateOpt) / 1000.0;
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, toa_s, config::kBeaconRadioLatencyS);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_spectrum_table_within_acma_digital_modulation_limits);
  RUN_TEST(test_beacon_latency_equals_airtime);
  return UNITY_END();
}
