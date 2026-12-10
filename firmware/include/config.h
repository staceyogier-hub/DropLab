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

// --- Timebase (Rule 6): Teensy micros64() is 1 MHz nominal ---
constexpr double kNominalTicksPerSecond = 1.0e6;

// --- Trigger / pre-trigger (Rule 7). Defaults; per-unit values may override. -
constexpr float kPretriggerSeconds = 2.0f;   // PRETRIGGER_S history window
constexpr float kRingSeconds = 0.25f;        // ISR->main queue depth (drain slack)
constexpr float kTrigGThresholdDefault = 3.0f;   // resultant g (INDICATIVE)
constexpr float kTrigKnThresholdDefault = 0.0f;  // kN; 0 disables by default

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
