// ADIS ADR firmware — core/sample_record.h
//
// Fixed-layout in-memory sample records that flow through the ring buffer from
// the sampling path to the logger. These are the UNITS OF ACQUISITION; the
// binary on-SD format is defined separately in core/log_format.h, and the host
// converter (tools/) turns the logged stream into the DropLab CSV schema:
//   node_id,t_s,ax_g,ay_g,az_g,roll_deg,pitch_deg,yaw_deg,alt_m,vz_mps,tension_kN
//
// Attitude (roll/pitch/yaw) and rate of descent (vz) are NOT computed on the
// node in these records — raw IMU/baro/GNSS values are logged and the host
// converter derives the CSV columns. Keeping fusion off the node keeps the
// sampling path deterministic (Rules 2/3).
//
// NOTE: the exact field set and packing is a reviewable design choice, not a
// hardware constant (see open questions in firmware/CLAUDE.md).

#pragma once

#include <cstdint>

namespace adis {

constexpr std::uint8_t kMaxLoadChannels = 5;  // ADS1220 load links per node

// Valid-field flags for MotionSample.flags.
enum MotionFlags : std::uint8_t {
  kHighGValid = 1u << 0,  // ADXL375 high-g accel populated
  kImuValid = 1u << 1,    // ISM330DHCX accel + gyro populated
  kBaroValid = 1u << 2,   // BMP390 altitude populated
};

// One synchronised motion sample from a STRUCT / CANOPY / EXTRACT node.
struct MotionSample {
  double t_s = 0.0;           // UTC seconds on the common timebase
  float hg_g[3] = {0, 0, 0};  // high-g accel x,y,z (g), ADXL375
  float imu_g[3] = {0, 0, 0}; // IMU accel x,y,z (g), ISM330DHCX
  float gyro_dps[3] = {0, 0, 0};  // IMU gyro x,y,z (deg/s)
  float alt_m = 0.0f;         // barometric altitude (m), BMP390
  std::uint16_t seq = 0;      // per-node sequence counter (wraps)
  std::uint8_t flags = 0;     // MotionFlags bitfield
  std::uint8_t _pad = 0;      // explicit padding to a predictable size
};

// One load-sample FRAME from a TENSION node (ADS1220, up to 5 channels). Rev B
// (12 Dec 2026): the CLK pins are tied to ground, so each ADS1220 runs on its own
// internal oscillator and fires its own DRDY — the channels are NOT clock-locked.
// Each channel therefore carries its OWN timestamp, captured at that channel's
// DRDY edge, stored as a signed microsecond OFFSET from the frame base t_s
// (ch_dt_us[c]); the absolute edge time is t_s + ch_dt_us[c]*1e-6. t_s is the
// frame base (the sample-tick time) and is what the trigger engine uses for
// timing/ordering. The logger writes ONE per-channel record per reading
// (channel, edge t_us, kN) — see core/log_format.h LoadSample — so the on-SD
// stream carries a channel number + timestamp per reading, and tools/adr2csv.py
// resamples the per-channel series onto one time grid. The µs offset (vs a full
// double per channel) keeps the ring/pre-trigger footprint modest while holding
// 1 µs resolution — the log's own resolution.
struct TensionSample {
  double t_s = 0.0;                             // frame base (sample-tick time), UTC s
  std::int32_t ch_dt_us[kMaxLoadChannels] = {0, 0, 0, 0, 0};  // per-channel edge offset (µs)
  float kN[kMaxLoadChannels] = {0, 0, 0, 0, 0}; // per-channel tension (kN)
  std::uint16_t seq = 0;                        // per-node sequence (wraps)
  std::uint8_t channel_count = 0;               // active channels in kN[]
  std::uint8_t flags = 0;                       // bits 0..n-1 valid
};

// Low-rate GNSS record (logged as its own record type, not on the fast path).
struct GnssSample {
  double t_s = 0.0;           // UTC seconds, common timebase at this fix
  float vz_mps = 0.0f;        // vertical velocity, negative for descent
  float alt_m = 0.0f;         // GNSS altitude (m)
  std::uint8_t fix_type = 0;  // 0=none,2=2D,3=3D (UBX-style)
  std::uint8_t sats = 0;
  std::uint8_t _pad[2] = {0, 0};
};

}  // namespace adis
