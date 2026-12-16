// Host unit tests for the binary log format (core/log_format.h) and the
// streaming LogWriter (core/log_writer.h). Exercises:
//   - CRC-32 against the canonical check vector;
//   - header serialise -> parse round-trip and CRC validation;
//   - a full file written by the firmware LogWriter -> MemoryLogSink, parsed
//     back record by record, values bit-exact and time exact to the microsecond;
//   - a corrupted record byte is detected by the record-area CRC;
//   - a file truncated before the footer is still parseable (reader resilience).
#include <unity.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "core/log_format.h"
#include "core/log_writer.h"
#include "sim/fake_sensors.h"

using namespace adis;
using namespace adis::logfmt;

void setUp() {}
void tearDown() {}

// --- little-endian readers mirroring the serialiser (independent of it) -------
static std::uint16_t rdU16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
static std::uint32_t rdU32(const std::uint8_t* p) {
  std::uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
  return v;
}
static std::uint64_t rdU64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return v;
}
static std::int64_t rdI64(const std::uint8_t* p) {
  return static_cast<std::int64_t>(rdU64(p));
}
static float rdF32(const std::uint8_t* p) {
  std::uint32_t bits = rdU32(p);
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

void test_crc32_check_vector() {
  const char* s = "123456789";
  const std::uint32_t c =
      crc32(reinterpret_cast<const std::uint8_t*>(s), 9);
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, c);
}

void test_crc32_incremental_equals_oneshot() {
  const std::uint8_t data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  std::uint32_t c = crc32_init();
  c = crc32_update(c, data, 4);
  c = crc32_update(c, data + 4, 6);
  TEST_ASSERT_EQUAL_HEX32(crc32(data, 10), crc32_final(c));
}

void test_header_roundtrip_and_crc() {
  HeaderInfo h;
  h.firmware_version = 0x00010203u;
  h.role = 4;
  h.channel_count = 2;
  h.row_rate_hz = 2000;
  h.time_source = 3;
  h.calibration_in_use = true;
  h.start_utc_us = 1234567890123456LL;
  h.est_time_error_us = -4200;
  std::strncpy(h.node_id, "TENSION", kNameLen);
  std::strncpy(h.channel_names[0], "SLING-L1", kNameLen);
  std::strncpy(h.channel_names[1], "SLING-APEX", kNameLen);

  std::uint8_t buf[kHeaderSize];
  TEST_ASSERT_EQUAL_UINT32(kHeaderSize, serialiseHeader(h, buf, sizeof(buf)));

  HeaderInfo g;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(buf, sizeof(buf), g, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);
  TEST_ASSERT_EQUAL_UINT32(0x00010203u, g.firmware_version);
  TEST_ASSERT_EQUAL_UINT16(4, g.role);
  TEST_ASSERT_EQUAL_UINT16(2, g.channel_count);
  TEST_ASSERT_EQUAL_UINT32(2000, g.row_rate_hz);
  TEST_ASSERT_EQUAL_UINT8(3, g.time_source);
  TEST_ASSERT_TRUE(g.calibration_in_use);
  TEST_ASSERT_EQUAL_INT64(1234567890123456LL, g.start_utc_us);
  TEST_ASSERT_EQUAL_INT64(-4200, g.est_time_error_us);
  TEST_ASSERT_EQUAL_STRING("TENSION", g.node_id);
  TEST_ASSERT_EQUAL_STRING("SLING-L1", g.channel_names[0]);
  TEST_ASSERT_EQUAL_STRING("SLING-APEX", g.channel_names[1]);

  // Flipping a header byte must fail the CRC.
  buf[50] ^= 0xFF;
  HeaderInfo bad;
  TEST_ASSERT_TRUE(parseHeader(buf, sizeof(buf), bad, crc_ok));
  TEST_ASSERT_FALSE(crc_ok);
}

// Per-channel calibration provenance (Rule 8 / item 4): the zero + scale the
// node used round-trip through the header at the documented offsets (272, 320).
void test_header_calibration_provenance_roundtrip() {
  HeaderInfo h;
  h.role = 4;
  h.channel_count = 5;
  h.calibration_in_use = true;
  for (int c = 0; c < 5; ++c) {
    h.cal_zero[c] = 100 + 10 * c;
    h.cal_scale[c] = 0.0004f + 0.00001f * static_cast<float>(c);
  }

  std::uint8_t buf[kHeaderSize];
  TEST_ASSERT_EQUAL_UINT32(kHeaderSize, serialiseHeader(h, buf, sizeof(buf)));

  // Fields land where docs/log-format.md says: cal_zero at 272, cal_scale at 320.
  TEST_ASSERT_EQUAL_INT32(100, static_cast<std::int32_t>(rdU32(buf + 272)));
  TEST_ASSERT_EQUAL_INT32(130, static_cast<std::int32_t>(rdU32(buf + 272 + 3 * 4)));
  TEST_ASSERT_EQUAL_FLOAT(0.0004f, rdF32(buf + 320));
  TEST_ASSERT_EQUAL_FLOAT(0.00043f, rdF32(buf + 320 + 3 * 4));

  HeaderInfo g;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(buf, sizeof(buf), g, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);
  for (int c = 0; c < 5; ++c) {
    TEST_ASSERT_EQUAL_INT32(100 + 10 * c, g.cal_zero[c]);
    TEST_ASSERT_EQUAL_FLOAT(0.0004f + 0.00001f * static_cast<float>(c), g.cal_scale[c]);
  }
}

// Build a small capture with the firmware LogWriter and return the byte stream.
static std::vector<std::uint8_t> buildCapture(std::uint16_t channels,
                                              std::uint64_t overruns) {
  sim::MemoryLogSink sink;
  sink.begin();
  LogWriter w(sink);

  HeaderInfo h;
  h.role = 4;
  h.channel_count = channels;
  h.row_rate_hz = 2000;
  std::strncpy(h.channel_names[0], "SLING-L1", kNameLen);
  std::strncpy(h.channel_names[1], "SLING-L2", kNameLen);
  w.begin(h, /*preallocate=*/4096);

  // Leading time-state record (Rule 6): GNSS (2), PPS source (3), 42 us.
  w.writeTimeState(999950, /*state=*/2, /*source=*/3, /*est_err_us=*/42);

  const float v0[2] = {1.5f, -2.25f};
  const float v1[2] = {3.125f, 0.0f};
  const float v2[2] = {-7.0f, 42.5f};
  w.writeSample(1000000, v0, channels, 0, 0x01);
  w.writeSample(1000500, v1, channels, 1, 0x03);
  w.writeTrigger(1000600, 4 /*Manual*/, 1, 0.0f);
  w.writeSample(1001000, v2, channels, 2, 0x00);

  w.finish(/*end_utc_us=*/1001000, overruns);
  TEST_ASSERT_FALSE(sink.open_);          // finish() closes the sink
  TEST_ASSERT_EQUAL_UINT64(4096, sink.preallocated);
  TEST_ASSERT_TRUE(sink.flushes > 0);
  return sink.bytes;
}

void test_writer_file_roundtrip_bit_exact() {
  const std::vector<std::uint8_t> bytes = buildCapture(2, /*overruns=*/7);

  // Size: header + 1 time-state + 3 samples + 1 trigger + footer.
  const std::size_t sample_sz = sampleRecordSize(2);
  TEST_ASSERT_EQUAL_UINT32(kHeaderSize + kTimeStateRecordSize + 3 * sample_sz +
                               kTriggerRecordSize + kFooterSize,
                           bytes.size());

  // Header parses with a valid CRC.
  HeaderInfo h;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(bytes.data(), bytes.size(), h, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);
  TEST_ASSERT_EQUAL_UINT16(2, h.channel_count);

  // Walk the record area by record type, checking values bit-exact and time
  // exact to the microsecond.
  const std::size_t rec_begin = kHeaderSize;
  const std::size_t rec_end = bytes.size() - kFooterSize;
  std::size_t off = rec_begin;
  int samples = 0, triggers = 0, timestates = 0;

  // time-state record (first)
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::TimeState),
                          bytes[off]);
  TEST_ASSERT_EQUAL_UINT8(2, bytes[off + 1]);  // state = Gnss
  TEST_ASSERT_EQUAL_UINT8(3, bytes[off + 2]);  // source = Pps
  TEST_ASSERT_EQUAL_INT64(999950, rdI64(&bytes[off + 4]));
  TEST_ASSERT_EQUAL_INT64(42, rdI64(&bytes[off + 12]));  // est_err_us
  off += kTimeStateRecordSize;
  ++timestates;

  // sample 0
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::Sample),
                          bytes[off]);
  TEST_ASSERT_EQUAL_HEX8(0x01, bytes[off + 1]);
  TEST_ASSERT_EQUAL_UINT16(0, rdU16(&bytes[off + 2]));
  TEST_ASSERT_EQUAL_INT64(1000000, rdI64(&bytes[off + 4]));
  TEST_ASSERT_EQUAL_FLOAT(1.5f, rdF32(&bytes[off + 12]));
  TEST_ASSERT_EQUAL_FLOAT(-2.25f, rdF32(&bytes[off + 16]));
  off += sample_sz;
  ++samples;

  // sample 1
  TEST_ASSERT_EQUAL_INT64(1000500, rdI64(&bytes[off + 4]));
  TEST_ASSERT_EQUAL_FLOAT(3.125f, rdF32(&bytes[off + 12]));
  off += sample_sz;
  ++samples;

  // trigger
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::Trigger),
                          bytes[off]);
  TEST_ASSERT_EQUAL_UINT8(4, bytes[off + 1]);  // Manual
  TEST_ASSERT_EQUAL_INT64(1000600, rdI64(&bytes[off + 4]));
  off += kTriggerRecordSize;
  ++triggers;

  // sample 2
  TEST_ASSERT_EQUAL_INT64(1001000, rdI64(&bytes[off + 4]));
  TEST_ASSERT_EQUAL_FLOAT(-7.0f, rdF32(&bytes[off + 12]));
  TEST_ASSERT_EQUAL_FLOAT(42.5f, rdF32(&bytes[off + 16]));
  off += sample_sz;
  ++samples;

  TEST_ASSERT_EQUAL_UINT32(rec_end, off);
  TEST_ASSERT_EQUAL_INT(3, samples);
  TEST_ASSERT_EQUAL_INT(1, triggers);
  TEST_ASSERT_EQUAL_INT(1, timestates);

  // Footer: magic, counts, and the record-area CRC-32 over [rec_begin,rec_end).
  const std::uint8_t* f = &bytes[rec_end];
  TEST_ASSERT_EQUAL_MEMORY(kFooterMagic, f, 4);
  TEST_ASSERT_EQUAL_UINT64(3, rdU64(f + 8));   // sample_count
  TEST_ASSERT_EQUAL_UINT64(7, rdU64(f + 16));  // overrun_count (Rule 4)
  TEST_ASSERT_EQUAL_UINT64(1, rdU64(f + 24));  // trigger_count
  const std::uint32_t stored_crc = rdU32(f + 40);
  const std::uint32_t computed =
      crc32(&bytes[rec_begin], rec_end - rec_begin);
  TEST_ASSERT_EQUAL_HEX32(computed, stored_crc);
  // footer self-CRC
  TEST_ASSERT_EQUAL_HEX32(crc32(f, 44), rdU32(f + 44));
}

void test_write_latency_record_roundtrip() {
  std::uint8_t buf[kWriteLatencyRecordSize];
  const std::size_t n =
      serialiseWriteLatency(/*t_us=*/1234567LL, /*max_write_us=*/8200u,
                            /*burst_count=*/2000u, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(kWriteLatencyRecordSize, n);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::WriteLatency),
                          buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0, buf[1]);  // reserved
  TEST_ASSERT_EQUAL_UINT16(2000u, rdU16(&buf[2]));
  TEST_ASSERT_EQUAL_INT64(1234567LL, rdI64(&buf[4]));
  TEST_ASSERT_EQUAL_UINT32(8200u, rdU32(&buf[12]));

  std::uint8_t tiny[kWriteLatencyRecordSize - 1];
  TEST_ASSERT_EQUAL_UINT32(0, serialiseWriteLatency(1, 1, 1, tiny, sizeof(tiny)));
}

// A write-latency record is a diagnostic: it rides in the CRC'd record area but
// is not counted as a sample or trigger, and the footer CRC still verifies.
void test_write_latency_not_counted_but_crc_covered() {
  sim::MemoryLogSink sink;
  sink.begin();
  LogWriter w(sink);
  HeaderInfo h;
  h.role = 4;
  h.channel_count = 2;
  h.row_rate_hz = 2000;
  w.begin(h, 0);

  const float v[2] = {1.0f, 2.0f};
  w.writeSample(1000000, v, 2, 0, 0);
  TEST_ASSERT_TRUE(w.writeWriteLatency(1000500, /*max_write_us=*/450u,
                                       /*burst_count=*/3u));
  w.writeSample(1000500, v, 2, 1, 0);
  w.finish(1000500, /*overruns=*/0);

  // The diagnostic did not inflate the sample/trigger counts.
  TEST_ASSERT_EQUAL_UINT64(2, w.sampleCount());
  TEST_ASSERT_EQUAL_UINT64(0, w.triggerCount());

  const std::vector<std::uint8_t>& bytes = sink.bytes;
  const std::size_t rec_begin = kHeaderSize;
  const std::size_t rec_end = bytes.size() - kFooterSize;
  // Size: header + sample + write-latency + sample + footer.
  TEST_ASSERT_EQUAL_UINT32(kHeaderSize + 2 * sampleRecordSize(2) +
                               kWriteLatencyRecordSize + kFooterSize,
                           bytes.size());
  // The write-latency record sits right after the first sample and reads back.
  const std::size_t wl = kHeaderSize + sampleRecordSize(2);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::WriteLatency),
                          bytes[wl]);
  TEST_ASSERT_EQUAL_UINT16(3u, rdU16(&bytes[wl + 2]));
  TEST_ASSERT_EQUAL_UINT32(450u, rdU32(&bytes[wl + 12]));
  // Footer CRC still covers the whole record area (diagnostic included).
  TEST_ASSERT_EQUAL_HEX32(crc32(&bytes[rec_begin], rec_end - rec_begin),
                          rdU32(&bytes[rec_end + 40]));
}

void test_corrupted_record_byte_detected() {
  std::vector<std::uint8_t> bytes = buildCapture(2, 0);
  const std::size_t rec_begin = kHeaderSize;
  const std::size_t rec_end = bytes.size() - kFooterSize;
  const std::uint32_t stored_crc = rdU32(&bytes[rec_end + 40]);

  // Flip one byte inside the record area; the stored CRC must no longer match.
  bytes[rec_begin + 13] ^= 0x01;
  const std::uint32_t recomputed =
      crc32(&bytes[rec_begin], rec_end - rec_begin);
  TEST_ASSERT_NOT_EQUAL(stored_crc, recomputed);
}

void test_truncated_file_still_readable() {
  std::vector<std::uint8_t> bytes = buildCapture(2, 0);
  // Drop the footer and everything after the first sample (power loss mid-stream).
  const std::size_t keep = kHeaderSize + kTimeStateRecordSize + sampleRecordSize(2);
  bytes.resize(keep);  // header + time-state + 1 sample only

  HeaderInfo h;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(bytes.data(), bytes.size(), h, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);  // header CRC is self-contained, survives truncation
  // The surviving sample record (after the time-state) is intact and reads back.
  const std::size_t s0 = kHeaderSize + kTimeStateRecordSize;
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::Sample),
                          bytes[s0]);
  TEST_ASSERT_EQUAL_INT64(1000000, rdI64(&bytes[s0 + 4]));
}

// Rev B: a TENSION channel's reading is one LoadSample record carrying its own
// channel index + timestamp. Layout and LogWriter counting are pinned here.
void test_loadsample_record_roundtrip() {
  std::uint8_t buf[kLoadSampleRecordSize];
  const std::size_t n = serialiseLoadSample(/*t_us=*/1234567LL, /*channel=*/3,
                                             /*seq=*/42, /*kN=*/12.5f, buf,
                                             sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(kLoadSampleRecordSize, n);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(RecordType::LoadSample), buf[0]);
  TEST_ASSERT_EQUAL_UINT8(3, buf[1]);                 // channel
  TEST_ASSERT_EQUAL_UINT16(42, rdU16(&buf[2]));       // seq
  TEST_ASSERT_EQUAL_INT64(1234567LL, rdI64(&buf[4])); // its own timestamp
  TEST_ASSERT_EQUAL_FLOAT(12.5f, rdF32(&buf[12]));    // kN
  std::uint8_t tiny[kLoadSampleRecordSize - 1];
  TEST_ASSERT_EQUAL_UINT32(0, serialiseLoadSample(1, 0, 0, 0.0f, tiny, sizeof(tiny)));
}

// A five-channel frame logs five LoadSample records, each with its channel's own
// timestamp; each counts as one sample. (Models Rev B per-channel logging.)
void test_loadsample_writer_counts_per_channel() {
  sim::MemoryLogSink sink;
  sink.begin();
  LogWriter w(sink);
  HeaderInfo h;
  h.role = 4;
  h.channel_count = 5;
  h.row_rate_hz = 2000;
  h.sample_rec_size = kLoadSampleRecordSize;  // TENSION uses LoadSample records
  w.begin(h, 0);
  // One frame: five channels at slightly different edge times (independent oscs).
  const std::int64_t base = 1000000;
  for (std::uint8_t c = 0; c < 5; ++c)
    TEST_ASSERT_TRUE(w.writeLoadSample(base + 7 * c, c, 0, 1.0f + c));
  w.finish(base, 0);
  TEST_ASSERT_EQUAL_UINT64(5, w.sampleCount());  // five readings, five samples
  // The header advertises the LoadSample record size.
  HeaderInfo g;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(sink.bytes.data(), sink.bytes.size(), g, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);
  TEST_ASSERT_EQUAL_UINT16(kLoadSampleRecordSize, g.sample_rec_size);
}

// Per-channel measured rate rides in the header (offset 368) and round-trips; the
// sample_rec_size override round-trips too.
void test_header_channel_rate_roundtrip() {
  HeaderInfo h;
  h.role = 4;
  h.channel_count = 5;
  h.sample_rec_size = kLoadSampleRecordSize;
  for (int c = 0; c < 5; ++c)
    h.channel_rate_hz[c] = 2000.0f - 8.0f * static_cast<float>(c);  // distinct rates

  std::uint8_t buf[kHeaderSize];
  TEST_ASSERT_EQUAL_UINT32(kHeaderSize, serialiseHeader(h, buf, sizeof(buf)));
  // Lands at offset 368 (just past cal_scale at 320 + 12*4).
  TEST_ASSERT_EQUAL_FLOAT(2000.0f, rdF32(buf + 368));
  TEST_ASSERT_EQUAL_FLOAT(2000.0f - 8.0f * 3, rdF32(buf + 368 + 3 * 4));

  HeaderInfo g;
  bool crc_ok = false;
  TEST_ASSERT_TRUE(parseHeader(buf, sizeof(buf), g, crc_ok));
  TEST_ASSERT_TRUE(crc_ok);
  TEST_ASSERT_EQUAL_UINT16(kLoadSampleRecordSize, g.sample_rec_size);
  for (int c = 0; c < 5; ++c)
    TEST_ASSERT_EQUAL_FLOAT(2000.0f - 8.0f * static_cast<float>(c), g.channel_rate_hz[c]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_crc32_check_vector);
  RUN_TEST(test_crc32_incremental_equals_oneshot);
  RUN_TEST(test_header_roundtrip_and_crc);
  RUN_TEST(test_header_calibration_provenance_roundtrip);
  RUN_TEST(test_loadsample_record_roundtrip);
  RUN_TEST(test_loadsample_writer_counts_per_channel);
  RUN_TEST(test_header_channel_rate_roundtrip);
  RUN_TEST(test_writer_file_roundtrip_bit_exact);
  RUN_TEST(test_write_latency_record_roundtrip);
  RUN_TEST(test_write_latency_not_counted_but_crc_covered);
  RUN_TEST(test_corrupted_record_byte_detected);
  RUN_TEST(test_truncated_file_still_readable);
  return UNITY_END();
}
