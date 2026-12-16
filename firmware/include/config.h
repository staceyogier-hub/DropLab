// ADIS ADR firmware — config.h
//
// Build-time tunables (Rule 8). Values that define the firmware IMAGE live
// here. Per-unit calibration constants (gains, offsets, load-cell scale, the
// node_id string) do NOT belong here — they are read at run time from a text
// file on the SD card keyed by node ID (Rule 8), so one image serves every unit
// of a role.
//
// The active role is selected by a -D ADIS_ROLE=... build flag per env; config
// code never edits this file to change role.
//
// This header is Arduino-free (no <Arduino.h>) so it can be included anywhere.

#pragma once

#include <cstddef>
#include <cstdint>

#include "core/lora_airtime.h"   // compile-time LoRa time-on-air
#include "core/sample_record.h"  // kMaxLoadChannels

// --- Node roles (one firmware image per role, selected at compile time) ---
#define ADIS_ROLE_STRUCT 1      // platform/load corners, load centre-top: 500 Hz
#define ADIS_ROLE_CANOPY 2      // mains canopy: 2000 Hz
#define ADIS_ROLE_EXTRACT 3     // extraction parachute: 2000 Hz
#define ADIS_ROLE_TENSION 4     // up to 5 load links via ADS1220: 2000 Hz
#define ADIS_ROLE_SYNCMASTER 5  // Sync Master beacon/arm/trigger transmitter

#ifndef ADIS_ROLE
// Default so host tooling / editors resolve; real builds set -D ADIS_ROLE=...
#define ADIS_ROLE ADIS_ROLE_STRUCT
#endif

namespace adis {
namespace config {

#if ADIS_ROLE == ADIS_ROLE_STRUCT
constexpr std::uint32_t kSampleRateHz = 500;
constexpr bool kHasHighG = true;
constexpr bool kHasImu = true;
constexpr bool kHasBaro = true;
constexpr bool kHasLoadAdc = false;
constexpr bool kIsTensionNode = false;
constexpr bool kIsSyncMaster = false;
constexpr std::uint8_t kLoadChannels = 0;
constexpr const char* kRoleName = "STRUCT";

#elif ADIS_ROLE == ADIS_ROLE_CANOPY
constexpr std::uint32_t kSampleRateHz = 2000;
constexpr bool kHasHighG = true;
constexpr bool kHasImu = true;
constexpr bool kHasBaro = true;
constexpr bool kHasLoadAdc = true;  // opening shock via load link
constexpr bool kIsTensionNode = false;
constexpr bool kIsSyncMaster = false;
constexpr std::uint8_t kLoadChannels = 1;
constexpr const char* kRoleName = "CANOPY";

#elif ADIS_ROLE == ADIS_ROLE_EXTRACT
constexpr std::uint32_t kSampleRateHz = 2000;
constexpr bool kHasHighG = true;
constexpr bool kHasImu = true;
constexpr bool kHasBaro = true;
constexpr bool kHasLoadAdc = true;  // extraction force via load link
constexpr bool kIsTensionNode = false;
constexpr bool kIsSyncMaster = false;
constexpr std::uint8_t kLoadChannels = 1;
constexpr const char* kRoleName = "EXTRACT";

#elif ADIS_ROLE == ADIS_ROLE_TENSION
constexpr std::uint32_t kSampleRateHz = 2000;
constexpr bool kHasHighG = false;
constexpr bool kHasImu = false;
constexpr bool kHasBaro = false;
constexpr bool kHasLoadAdc = true;
constexpr bool kIsTensionNode = true;
constexpr bool kIsSyncMaster = false;
constexpr std::uint8_t kLoadChannels = kMaxLoadChannels;  // up to 5 load links
constexpr const char* kRoleName = "TENSION";

#elif ADIS_ROLE == ADIS_ROLE_SYNCMASTER
constexpr std::uint32_t kSampleRateHz = 0;  // does not sample sensors
constexpr bool kHasHighG = false;
constexpr bool kHasImu = false;
constexpr bool kHasBaro = false;
constexpr bool kHasLoadAdc = false;
constexpr bool kIsTensionNode = false;
constexpr bool kIsSyncMaster = true;
constexpr std::uint8_t kLoadChannels = 0;
constexpr const char* kRoleName = "SYNCMASTER";

#else
#error "Unknown ADIS_ROLE"
#endif

// --- LoRa control link (915 MHz band, CONTROL ONLY — Rule 1) ---
// DEFAULTS, all UNVERIFIED: CONFIRM every value against the Australian
// Radiocommunications (Low Interference Potential Devices) Class Licence for the
// 915-928 MHz band (ACMA) AND any Defence frequency clearance for the trial
// before transmitting. These are conservative starting values, not legal advice.
// Fixed channel. Centre 919.9 MHz with a 500 kHz occupied bandwidth spans
// 919.65-920.15 MHz, well inside the 915-928 MHz band edges (>0.6 MHz margin
// each side). UNCONFIRMED - ACMA LIPD.
constexpr std::uint32_t kLoraFrequencyHz = 919'900'000;  // fixed channel in 915-928
// 500 kHz: a wider bandwidth spreads the same power over more spectrum (lower
// PSD, mW/3kHz) and cuts time-on-air ~4x vs 125 kHz (lower duty, lower collision
// risk on a one-master many-node link). Trade-off: ~6 dB less link budget than
// 125 kHz, i.e. shorter range / less margin — acceptable for a drop-zone control
// link, re-evaluate on the bench. Occupied BW ~= this value; keep it inside the
// band edges at the chosen centre. UNCONFIRMED - ACMA LIPD.
constexpr std::uint32_t kLoraBandwidthHz = 500'000;      // 500 kHz occupied
constexpr std::uint8_t kLoraSpreadingFactor = 7;         // SF7
constexpr std::uint8_t kLoraCodingRateDenom = 5;         // 4/5 (the "CR+4" = 5)
constexpr std::uint8_t kLoraPreambleSymbols = 8;
constexpr bool kLoraExplicitHeader = true;
constexpr bool kLoraCrcOn = true;
constexpr bool kLoraLowDataRateOpt = false;              // not needed at SF7/500k
// TX power (conducted, at the SX1276 PA). EIRP = this + antenna gain - cable loss
// must stay <= 30 dBm (1 W) and the PSD <= 25 mW in any 3 kHz for the 915-928
// digital-modulation class-licence rows. 20 dBm (~100 mW) conducted + 2 dBi -
// 0.5 dB gives ~21.5 dBm (~141 mW) EIRP — still far under 1 W; see
// docs/radio-protocol.md for the full sum. This matches the reference
// SyncMaster.ino (LORA_TX_POWER 20) and is chosen for link margin on a
// safety-critical trigger link. NOTE: +20 dBm requires the RFM95W PA_BOOST pin
// and the PaDac high-power setting in the (still-unwritten) SX127x driver, and
// raises TX current. CONFIRM against the class licence and the fitted antenna.
// UNCONFIRMED - ACMA LIPD.
constexpr std::int8_t kLoraTxPowerDbm = 20;
// Fitted-antenna gain and feed loss, for the EIRP / PSD sum. Placeholder values
// for a small 915 MHz whip + short pigtail; measure the real figures on the
// built unit. UNCONFIRMED - ACMA LIPD.
constexpr float kLoraAntennaGainDbi = 2.0f;
constexpr float kLoraCableLossDb = 0.5f;
// Self-imposed courtesy duty cap. NOTE: the ACMA LIPD 915-928 digital-modulation
// rows set EIRP + PSD limits but NO mandatory duty-cycle limit, so this is
// advisory, not a licence requirement. The 1 Hz SYNC beacon alone is ~1.16 %
// at 500 kHz (one 11.584 ms packet per second), which EXCEEDS 1 %; raise this
// cap or slow the beacon if a hard duty budget is imposed. UNCONFIRMED - ACMA LIPD.
constexpr std::uint8_t kLoraDutyCyclePercent = 1;
constexpr std::uint32_t kLoraBeaconPeriodMs = 1000;      // 1 Hz sync beacon

// Airtime for the 14-byte control packet at the settings above (computed, not
// guessed — core/lora_airtime.h). The node subtracts it on receive to recover
// the transmit instant. ~11.584 ms at SF7 / BW500 / CR4-5, 14-byte payload
// (was ~46.3 ms at BW125). This value tracks kLoraBandwidthHz automatically.
constexpr double kLoraAirtimeMs = lora::timeOnAirMs(
    kLoraSpreadingFactor, static_cast<double>(kLoraBandwidthHz),
    kLoraCodingRateDenom, /*payload_bytes=*/14, kLoraPreambleSymbols,
    kLoraExplicitHeader, kLoraCrcOn, kLoraLowDataRateOpt);
constexpr double kLoraAirtimeS = kLoraAirtimeMs / 1000.0;

// --- Timebase (Rule 6): Teensy micros() is 1 MHz nominal ---
constexpr double kNominalTicksPerSecond = 1.0e6;

// Discipline/estimator tunables for core/timebase.h. All times are in SECONDS
// unless the name says otherwise. These bound a modest TCXO/crystal; they are
// deliberately conservative so the reported error is always an upper bound.
constexpr std::size_t kTimebaseWindow = 32;      // PPS/beacon pairs in the LSQ fit
constexpr double kPpsOutlierS = 0.0015;          // reject a pulse this far off the fit
constexpr double kBeaconOutlierS = 0.010;        // beacon packets are coarser
constexpr double kPpsFloorErrS = 1.0e-6;         // PPS capture jitter floor (1 us)
constexpr double kBeaconFloorErrS = 500.0e-6;    // beacon latency jitter floor (500 us)
constexpr double kRtcErrorS = 1.0;               // DS3231 free-run absolute error (+/-1 s)
constexpr double kBeaconRadioLatencyS = kLoraAirtimeS;  // = packet airtime (subtracted on rx)

// Timeouts before a locked source is declared lost (ticks, at nominal rate).
constexpr std::uint64_t kPpsTimeoutTicks = 2'500'000;      // 2.5 s (miss >1 pulse)
constexpr std::uint64_t kBeaconTimeoutTicks = 5'000'000;   // 5 s
constexpr std::uint64_t kHoldoverMaxTicks = 1'800'000'000; // 30 min then drop to RTC

// Holdover error growth: reported_err = e_entry + rate_unc*dt + drift*dt^2.
// rate_unc bounds the residual frequency error at the moment of loss; drift
// bounds how fast the oscillator frequency itself moves (ppm per second).
constexpr double kHoldoverRateUncPpm = 0.2;      // +/-0.2 ppm residual rate error
constexpr double kHoldoverDriftPpmPerS = 0.01;   // <=0.01 ppm/s frequency drift bound

// --- Trigger / pre-trigger (Rule 7). Per-ROLE, build-time. These are NOT in the
// per-unit SD calibration file (CALIB.TXT holds node_id + load zero/scale only);
// see docs/calibration-file.md. ------------------------------------------------
constexpr float kPretriggerSeconds = 3.0f;   // PRETRIGGER_S history window (reference 3.0 s)
constexpr float kRingSeconds = 0.25f;        // ISR->main queue depth (drain slack)
constexpr float kTrigGThresholdDefault = 2.5f;   // resultant g (reference default; per-role, not SD)
constexpr float kTrigKnThresholdDefault = 5.0f;  // kN (reference default; per-role, not SD)
// Time-based debounce (reference SyncMaster/ADR scheme): a threshold crossing
// fires IMMEDIATELY; a further crossing within this window is suppressed. The
// trigger engine is single-shot per arm (one trigger per capture, like the
// reference's triggerT latch), so this is a re-trigger lockout, not a
// confirmation delay. Consequence (intended, per the reference): a single
// over-threshold sample DOES fire a capture — there is no 2-sample spike
// deglitch. Validate noise immunity on real sensor data (see the UNVERIFIED
// list).
constexpr std::uint16_t kTriggerDebounceMs = 50;
constexpr float kPostTriggerSeconds = 12.0f;  // keep logging this long post-trigger (reference 12.0 s)

// --- Node application (state machine, power, watchdog) ---
constexpr float kLowBatteryVolts = 3.3f;        // stop logging cleanly below this
constexpr std::uint32_t kWatchdogTimeoutMs = 2000;  // main-loop stall -> reset
constexpr std::uint8_t kExpectedNodeCount = 12;     // Sync Master roll-call size

// Expected node IDs in the roll-call, using the restored reference config.h
// naming scheme (its ADR_NODE_ID examples): four platform corners, four load
// corners, the load centre-top, the mains canopy, the extraction node, and the
// load-link tension box. A unit's real id can still be overridden from its SD
// calibration file (Rule 8). The TENSION box answers the roll-call with this one
// radio id; it logs its individual sling legs as separate CSV node_ids
// (SLING-L1..L4, SLING-APEX in app/sampling.cpp) — those are channel row ids, not
// roll-call ids. The ORDER fixes each node's reply slot, so do not reorder
// without re-checking the slot plan. Each is <= control::kNodeIdLen (8) chars so
// it fits the reply packet's node_id field; the static_assert keeps the count
// honest.
constexpr const char* kExpectedNodeIds[kExpectedNodeCount] = {
    "PLT-FL",  "PLT-FR",  "PLT-RL",  "PLT-RR",   // platform corners
    "LOAD-FL", "LOAD-FR", "LOAD-RL", "LOAD-RR",   // load-link corners
    "LOAD-CT",                                    // load centre-top
    "CANOPY",                                     // mains canopy
    "EXTRACT",                                    // extraction parachute
    "TENSION"};                                   // load-link tension box (sling legs -> SLING-* rows)
static_assert(sizeof(kExpectedNodeIds) / sizeof(kExpectedNodeIds[0]) ==
                  kExpectedNodeCount,
              "kExpectedNodeIds must have exactly kExpectedNodeCount entries");
// Each node answers a PING in a slot derived from its index in kExpectedNodeIds
// so the replies do not collide. The slot must exceed one reply's airtime
// (~14.1 ms for the 22-byte 0xAE packet at SF7/BW500; was ~57 ms at BW125) plus
// turnaround; 100 ms leaves comfortable margin. UNVERIFIED on hardware.
constexpr std::uint32_t kReplySlotMs = 100;

// --- Sync Master console application (role SYNCMASTER) ---
// Each ARM/TRIGGER/DISARM is transmitted this many times reusing ONE sequence,
// so a single lost packet does not matter and the nodes' de-dup drops the extras.
constexpr int kCommandRepeats = 3;
// Arm safety: the ARM button must be HELD this long to arm (an alternative to a
// typed `arm confirm`); holding BOTH buttons toggles transmit inhibit (the
// in-aircraft RADIO OFF). Momentary bounces below these windows do nothing.
constexpr std::uint32_t kArmHoldMs = 1000;
constexpr std::uint32_t kInhibitHoldMs = 1500;
// How long the master listens for replies after a PING = every node's slot plus
// a margin (the last node's slot is (count-1)*kReplySlotMs, plus one slot).
constexpr std::uint32_t kReplyWindowMs =
    static_cast<std::uint32_t>(kExpectedNodeCount) * kReplySlotMs + 100u;
// Beacons are frequent (1 Hz); log one to the SD event log at most this often so
// the trial log is not swamped (commands/replies/state changes are logged in full).
constexpr std::uint32_t kBeaconLogPeriodMs = 60'000;
constexpr float kMasterLowBatteryVolts = 3.3f;  // Sync Master low-battery warning
constexpr std::uint32_t kTriggerPulseMs = 50;    // wired trigger output pulse (pin 6)

// --- ADS1220 sample clocking (Rev B hardware, reconciled 12 Dec 2026) --------
// The Rev B carrier ties every ADS1220 CLK pin to ground (R26 = 0 Ω FITTED, R25
// DNP — ADR_RevB BOM/README), so each load-cell ADC runs on its OWN internal
// oscillator (TI nominal 4.096 MHz, ~±2 % part-to-part). There is NO shared ADC
// clock, and Teensy pin 33 (ADC_CLK_T, pins::kLoadAdcClkOut) is a SPARE: in the
// default build nothing drives it and it stays an input / high-impedance.
//
// Because the oscillators are independent, every TENSION channel runs at its own
// rate and is read + timestamped on its OWN DRDY edge (pins 15/23/24/25/28). The
// log carries a per-channel timestamp per reading (log_format LoadSample record)
// and tools/adr2csv.py resamples the channels onto one time grid. The per-channel
// MEASURED sample rate is written into the file header (core/channel_rate.h),
// REPLACING the old shared-clock once-a-second "out of step" cross-check.
//
// The shared-external-clock variant (fit R25, remove R26 — "never both", per the
// ADR_RevB README) is kept ONLY as an opt-in build behind ADIS_ADS1220_SHARED_CLOCK;
// it would drive pin 33 from the Teensy FlexPWM. It is OFF by default on Rev B and
// remains UNVERIFIED (CLK-pin availability on the Olimex BB-ADS1220, the achieved
// FlexPWM frequency, and whether the ADS1220 needs a register setting to accept an
// external clock are all open datasheet questions — Rule 11).
#if defined(ADIS_ADS1220_SHARED_CLOCK)
constexpr bool kAds1220ExternalClock = true;   // opt-in: shared ext clock on pin 33
#else
constexpr bool kAds1220ExternalClock = false;  // Rev B DEFAULT: internal osc, pin 33 spare
#endif
// FlexPWM target for the opt-in shared-clock build only; range UNVERIFIED.
constexpr double kAds1220ExtClockTargetHz = 4'096'000.0;  // TI nominal fCLK
// After a RESET the device needs a short settle before the first WREG (datasheet).
constexpr std::uint32_t kAds1220ResetDelayUs = 500;  // UNVERIFIED on hardware
// In the opt-in shared-clock build, reading every channel inside the channel-0
// DRDY interrupt must leave at least this fraction of the row period free.
constexpr float kAds1220MaxReadDutyFraction = 0.5f;  // >= 50% of the period stays free

// The ISR->main ring only needs to cover SD write-latency bursts, so it is
// small; the rolling pre-trigger HISTORY is held separately (see
// core/pretrigger.h) and sized to PRETRIGGER_S. The Sync Master samples nothing,
// so both are forced to a minimal, non-zero size.
constexpr std::uint32_t kRingCapacity =
    kSampleRateHz > 0
        ? (static_cast<std::uint32_t>(static_cast<float>(kSampleRateHz) *
                                      kRingSeconds) > 64u
               ? static_cast<std::uint32_t>(static_cast<float>(kSampleRateHz) *
                                            kRingSeconds)
               : 64u)
        : 16u;

constexpr std::uint32_t kPretriggerCapacity =
    kSampleRateHz > 0
        ? static_cast<std::uint32_t>(static_cast<float>(kSampleRateHz) *
                                     kPretriggerSeconds)
        : 16u;

}  // namespace config
}  // namespace adis
