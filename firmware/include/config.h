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
constexpr std::uint32_t kLoraFrequencyHz = 919'900'000;  // within 915-928 MHz
constexpr std::uint32_t kLoraBandwidthHz = 125'000;      // 125 kHz
constexpr std::uint8_t kLoraSpreadingFactor = 7;         // SF7
constexpr std::uint8_t kLoraCodingRateDenom = 5;         // 4/5 (the "CR+4" = 5)
constexpr std::uint8_t kLoraPreambleSymbols = 8;
constexpr bool kLoraExplicitHeader = true;
constexpr bool kLoraCrcOn = true;
constexpr bool kLoraLowDataRateOpt = false;              // not needed at SF7/125k
// TX power set so radiated power stays under 1 W EIRP and under 25 mW in any
// 3 kHz (PSD limit). 14 dBm = 25 mW conducted is a conservative start; CONFIRM
// against the class licence and the fitted antenna gain. UNVERIFIED.
constexpr std::int8_t kLoraTxPowerDbm = 14;
constexpr std::uint8_t kLoraDutyCyclePercent = 1;        // CONFIRM any duty limit
constexpr std::uint32_t kLoraBeaconPeriodMs = 1000;      // 1 Hz sync beacon

// Airtime for the 14-byte control packet at the settings above (computed, not
// guessed — core/lora_airtime.h). The node subtracts it on receive to recover
// the transmit instant. ~46.3 ms at SF7 / BW125 / CR4-5, 14-byte payload.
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

// --- Trigger / pre-trigger (Rule 7). Defaults; per-unit values may override. -
constexpr float kPretriggerSeconds = 2.0f;   // PRETRIGGER_S history window
constexpr float kRingSeconds = 0.25f;        // ISR->main queue depth (drain slack)
constexpr float kTrigGThresholdDefault = 3.0f;   // resultant g (INDICATIVE)
constexpr float kTrigKnThresholdDefault = 0.0f;  // kN; 0 disables by default
// A threshold must hold for this many CONSECUTIVE samples before it fires, so a
// single noisy sample cannot trigger a capture while a real event still does.
constexpr std::uint16_t kTriggerDebounceSamples = 2;
constexpr float kPostTriggerSeconds = 10.0f;  // keep logging this long post-trigger

// --- Node application (state machine, power, watchdog) ---
constexpr float kLowBatteryVolts = 3.3f;        // stop logging cleanly below this
constexpr std::uint32_t kWatchdogTimeoutMs = 2000;  // main-loop stall -> reset
constexpr std::uint8_t kExpectedNodeCount = 11;     // Sync Master roll-call size

// Expected node IDs in the roll-call. PLACEHOLDER names — UNVERIFIED (open
// question #9: the real per-unit ids are set in each unit's SD calibration
// file). Keep the count in step with kExpectedNodeCount; each is <=
// control::kNodeIdLen (8) chars so it fits the reply packet's node_id field.
constexpr const char* kExpectedNodeIds[kExpectedNodeCount] = {
    "ADR-01", "ADR-02", "ADR-03", "ADR-04", "ADR-05", "ADR-06",
    "ADR-07", "ADR-08", "ADR-09", "ADR-10", "ADR-11"};
// Each node answers a PING in a slot derived from its index in kExpectedNodeIds
// so the replies do not collide. The slot must exceed one reply's airtime
// (~57 ms for the 22-byte 0xAE packet) plus turnaround; UNVERIFIED on hardware.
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

// --- ADS1220 sample clocking (open question #3, resolved — see CLAUDE.md) ---
// Force nodes clock each row off the ADS1220 DRDY edge, NOT an IntervalTimer tick.
// PREFERRED: a common external clock on every ADS1220 CLK pin from
// pins::kLoadAdcClkOut (FlexPWM). The ADS1220 data rate scales with its clock, so
// at the target external clock the nominal row rate is kSampleRateHz; the ACHIEVED
// FlexPWM frequency and the resulting measured rate must be stated (UNVERIFIED).
constexpr double kAds1220ExtClockTargetHz = 4'096'000.0;  // TI nominal fCLK; range UNVERIFIED
#if defined(ADIS_ADS1220_INTERNAL_CLOCK)
constexpr bool kAds1220ExternalClock = false;  // fallback: internal osc + per-device DRDY
#else
constexpr bool kAds1220ExternalClock = true;   // preferred: shared ext clock + channel-0 DRDY
#endif
// After a RESET the device needs a short settle before the first WREG (datasheet).
constexpr std::uint32_t kAds1220ResetDelayUs = 500;  // UNVERIFIED on hardware
// Reading every active channel inside the channel-0 DRDY interrupt must leave at
// least this fraction of the row period free (open question #3 budget check).
constexpr float kAds1220MaxReadDutyFraction = 0.5f;  // >= 50% of the period stays free
// Per-second data-ready cross-check: if a channel is out of step with channel 0
// by more than this many expected edges, flag the rows and raise a fault.
constexpr std::uint8_t kAds1220SyncMissTolerance = 1;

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
