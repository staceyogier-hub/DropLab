// ADIS ADR firmware — core/logging.h
//
// Binary on-SD log framing (Rule 5). The node writes a compact binary stream;
// a host tool (tools/) converts it to the exact DropLab CSV schema. This header
// defines the framing only — pure serialisation with no SD/Arduino dependency,
// so it is fully host-testable. Actual SD writes go through hal::ILogSink.
//
// Stream shape:  [FileHeader] then records, each: RecordHeader | payload | CRC16
// Every record is length-prefixed and CRC16-CCITT protected so a truncated or
// corrupt tail (e.g. power loss on impact) is detectable and the rest
// recoverable by the host converter.
//
// Rule 4: the ring-buffer overrun count is written as a Status record
// (periodically and at close), so dropped samples are never silent.
//
// Endianness: little-endian (Cortex-M7 and typical host); recorded in header.

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {

constexpr std::uint32_t kLogMagic = 0x41445231;  // "ADR1"
constexpr std::uint16_t kLogVersion = 1;

enum class RecordType : std::uint8_t {
  Motion = 1,
  Tension = 2,
  Gnss = 3,
  Trigger = 4,
  Status = 5,
};

// File header, written once at the top of each log file.
struct FileHeader {
  std::uint32_t magic = kLogMagic;
  std::uint16_t version = kLogVersion;
  std::uint8_t little_endian = 1;
  std::uint8_t role = 0;             // ADIS_ROLE_*
  char node_id[16] = {0};            // e.g. "PLT-FL", "CANOPY", "SLING-L1"
  std::uint32_t sample_rate_hz = 0;
  std::uint8_t timebase_source = 0;  // TimeSync::Source
  std::uint8_t _pad[3] = {0, 0, 0};
  double start_utc = 0.0;            // UTC seconds at file open
  double timebase_est_error_s = 0.0; // estimated time error (Rule 6)
};

// CRC16-CCITT (poly 0x1021, init 0xFFFF). Pure, host-testable.
std::uint16_t crc16_ccitt(const std::uint8_t* data, std::size_t len,
                          std::uint16_t crc = 0xFFFF);

// Serialise the file header into `out` (>= sizeof(FileHeader) bytes). Returns
// bytes written, or 0 if too small.
std::size_t serialiseFileHeader(const FileHeader& h, std::uint8_t* out,
                                std::size_t out_cap);

// Frame one record: RecordHeader(type,len) + payload + CRC16 into `out`.
// Layout: [type][len][payload...][crc_lo][crc_hi]; CRC over [type,len,payload].
// Returns total bytes written (len + 4), or 0 if too small or len > 255.
std::size_t frameRecord(RecordType type, const std::uint8_t* payload,
                        std::uint8_t len, std::uint8_t* out, std::size_t out_cap);

// Parse one framed record from `in`. Returns bytes consumed and sets outputs;
// *crc_ok reports whether the CRC matched. Returns 0 if `in` is incomplete.
std::size_t parseRecord(const std::uint8_t* in, std::size_t in_len,
                        RecordType* type, const std::uint8_t** payload,
                        std::uint8_t* payload_len, bool* crc_ok);

}  // namespace adis
