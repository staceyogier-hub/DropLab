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
constexpr double kBeaconRadioLatencyS = 2.0e-3;  // fixed Sync Master -> node air latency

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

// --- LoRa control link (915 MHz band, CONTROL ONLY — Rule 1) ---
// DEFAULTS, marked for the operator to CONFIRM against the Australian
// Radiocommunications (Low Interference Potential Devices) Class Licence for the
// 915-928 MHz band (administered by the ACMA). These are deliberately
// conservative starting values and are NOT legal advice; CONFIRM the permitted
// frequency, maximum EIRP and any duty-cycle limit against the class licence in
// force before transmitting. UNVERIFIED (regulatory + against SyncMaster.ino).
constexpr std::uint32_t kLoraFrequencyHz = 919'900'000;  // mid-band, off the edges
constexpr std::int8_t kLoraTxPowerDbm = 14;       // 25 mW; CONFIRM max EIRP allowed
constexpr std::uint8_t kLoraDutyCyclePercent = 1;  // CONFIRM any duty-cycle limit
constexpr std::uint32_t kLoraBeaconPeriodMs = 1000;  // 1 Hz sync beacon cadence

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
