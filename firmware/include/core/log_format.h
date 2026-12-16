// ADIS ADR firmware — core/log_format.h
//
// On-SD binary log format (v1). Fixed-size header and footer, fixed-size
// records (sample + trigger), CRC-32 over the record area in the footer. All
// little-endian, byte layout independent of compiler padding (fields are
// written explicitly). The authoritative specification is docs/log-format.md;
// tools/adr2csv.py reads the same layout and must stay in step with it.
//
// Framework-free and host-testable; the actual SD writes go through
// hal::ILogSink via core/log_writer.h.

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {
namespace logfmt {

// "ADR1" file magic, "ADRF" footer magic.
constexpr std::uint8_t kFileMagic[4] = {'A', 'D', 'R', '1'};
constexpr std::uint8_t kFooterMagic[4] = {'A', 'D', 'R', 'F'};

constexpr std::uint16_t kFormatVersion = 1;
constexpr std::size_t kHeaderSize = 512;   // one SD sector; eases pre-allocation
constexpr std::size_t kFooterSize = 48;
constexpr std::size_t kMaxChannels = 12;   // channel-name slots in the header
constexpr std::size_t kNameLen = 16;       // fixed width of each name field

enum class RecordType : std::uint8_t {
  Sample = 1,
  Trigger = 2,
  TimeState = 3,
  WriteLatency = 4,
  LoadSample = 5,  // one TENSION channel's reading (channel + its own timestamp)
};

// Fixed record sizes (bytes).
//   Sample      : type(1) flags(1) seq(2) t_us(8) + channel_count * float32
//   Trigger     : type(1) source(1) seq(2) t_us(8) value(4)
//   TimeState   : type(1) state(1) source(1) rsvd(1) t_us(8) est_err_us(8) rsvd(4)
//   WriteLatency: type(1) rsvd(1) burst_count(2) t_us(8) max_write_us(4)
//   LoadSample  : type(1) channel(1) seq(2) t_us(8) value_kN(4)
// A TENSION node (Rev B) logs LoadSample records — one per channel reading, each
// with the channel's OWN DRDY-edge timestamp (the ADS1220s are not clock-locked)
// — instead of the all-channels-share-one-timestamp Sample record. The header's
// sample_rec_size then holds kLoadSampleRecordSize (see HeaderInfo).
constexpr std::size_t sampleRecordSize(std::uint16_t channel_count) {
  return 12 + 4u * channel_count;
}
constexpr std::size_t kTriggerRecordSize = 16;
constexpr std::size_t kTimeStateRecordSize = 24;
constexpr std::size_t kWriteLatencyRecordSize = 16;
constexpr std::size_t kLoadSampleRecordSize = 16;

// In-memory view of the header (not the wire layout).
struct HeaderInfo {
  std::uint16_t format_version = kFormatVersion;
  std::uint32_t firmware_version = 0;   // (major<<16)|(minor<<8)|patch
  std::uint16_t role = 0;               // ADIS_ROLE_*
  std::uint16_t channel_count = 0;
  std::uint32_t row_rate_hz = 0;        // NOMINAL row rate (Hz)
  // On-SD record size for this role's per-sample record. 0 => auto
  // (sampleRecordSize(channel_count)); a TENSION node sets kLoadSampleRecordSize
  // because it logs per-channel LoadSample records, not one Sample per row.
  std::uint16_t sample_rec_size = 0;
  std::uint8_t time_source = 0;         // Timebase::State at capture start
  bool calibration_in_use = false;
  std::int64_t start_utc_us = 0;
  std::int64_t est_time_error_us = 0;
  char node_id[kNameLen + 1] = {0};
  char calibration_id[kNameLen + 1] = {0};
  char channel_names[kMaxChannels][kNameLen + 1] = {{0}};
  // Per-channel calibration provenance (Rule 8): the exact zero count and
  // scale (kN/count) the node used at capture time, so a CSV carries the
  // numbers it was produced with rather than an unverifiable "calibrated" flag.
  // Populated from the SD calibration store for load channels; left zero for
  // motion channels and for an uncalibrated capture. kN = (raw-zero)*scale.
  std::int32_t cal_zero[kMaxChannels] = {0};   // raw ADC count at zero load
  float cal_scale[kMaxChannels] = {0};         // kN per count; 0 => not calibrated
  // Per-channel MEASURED sample rate (Hz) at capture time (Rev B: the ADS1220s
  // run on independent internal oscillators, so each channel has its own rate).
  // Replaces the old shared-clock "out of step" cross-check. 0 => not measured;
  // tools/adr2csv.py also recomputes the rate from the logged per-channel
  // timestamps and reports both. Lives in previously-reserved header space.
  float channel_rate_hz[kMaxChannels] = {0};
};

// In-memory view of the footer.
struct FooterInfo {
  std::uint64_t sample_count = 0;
  std::uint64_t overrun_count = 0;
  std::uint64_t trigger_count = 0;
  std::int64_t end_utc_us = 0;
  std::uint32_t record_area_crc32 = 0;
};

// --- CRC-32 (reflected, poly 0xEDB88320, init/xorout 0xFFFFFFFF) ---
// Matches Python zlib.crc32 / binascii.crc32. Check("123456789") = 0xCBF43926.
std::uint32_t crc32_init();
std::uint32_t crc32_update(std::uint32_t crc, const std::uint8_t* data,
                           std::size_t len);
std::uint32_t crc32_final(std::uint32_t crc);
std::uint32_t crc32(const std::uint8_t* data, std::size_t len);

// --- Serialisers (return bytes written, or 0 if the buffer is too small) ---
// Writes the full kHeaderSize-byte header incl. trailing header CRC-32.
std::size_t serialiseHeader(const HeaderInfo& h, std::uint8_t* out,
                            std::size_t out_cap);

// One sample record of sampleRecordSize(channel_count) bytes.
std::size_t serialiseSample(std::int64_t t_us, const float* channels,
                            std::uint16_t channel_count, std::uint16_t seq,
                            std::uint8_t flags, std::uint8_t* out,
                            std::size_t out_cap);

// One LoadSample record of kLoadSampleRecordSize bytes: a single TENSION channel's
// reading (channel index, its own DRDY-edge timestamp t_us, value in kN).
std::size_t serialiseLoadSample(std::int64_t t_us, std::uint8_t channel,
                                std::uint16_t seq, float kN, std::uint8_t* out,
                                std::size_t out_cap);

// One trigger record of kTriggerRecordSize bytes.
std::size_t serialiseTrigger(std::int64_t t_us, std::uint8_t source,
                             std::uint16_t seq, float value, std::uint8_t* out,
                             std::size_t out_cap);

// One time-state record of kTimeStateRecordSize bytes (Rule 6: the disciplined
// timebase's state + estimated error, written whenever either changes).
std::size_t serialiseTimeState(std::int64_t t_us, std::uint8_t state,
                               std::uint8_t source, std::int64_t est_err_us,
                               std::uint8_t* out, std::size_t out_cap);

// One write-latency diagnostic record of kWriteLatencyRecordSize bytes. The
// firmware emits one per flush interval carrying the worst SD write-burst time
// (microseconds) observed since the last record and how many bursts it covers.
// Diagnostic only: not a sample/trigger, so it is excluded from the CSV but is
// read by tools/adr_report.py to build the SD write-latency histogram.
std::size_t serialiseWriteLatency(std::int64_t t_us, std::uint32_t max_write_us,
                                  std::uint16_t burst_count, std::uint8_t* out,
                                  std::size_t out_cap);

// Full kFooterSize-byte footer incl. trailing footer CRC-32.
std::size_t serialiseFooter(const FooterInfo& f, std::uint8_t* out,
                            std::size_t out_cap);

// --- Parse (host-side helpers for tests; the reference reader is adr2csv.py) -
bool parseHeader(const std::uint8_t* in, std::size_t in_len, HeaderInfo& out,
                 bool& crc_ok);

}  // namespace logfmt
}  // namespace adis
