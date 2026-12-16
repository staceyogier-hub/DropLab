// Host unit tests for the watchdog stall detector (core/watchdog.h) and the
// watchdog-restart data-safety property: a restart part-way through a capture
// yields TWO readable files with NO overlap in time.
//
// The restart case combines three guarantees the firmware relies on:
//   * the node re-arms onto a FRESH file index on boot (core/node_state.h, see
//     test_node_state) so the second capture never overwrites the first;
//   * timestamps are absolute UTC (Rule 6), which keeps moving forward across
//     the reboot, so the second file's samples are strictly later; and
//   * a file left without a footer (power/stall mid-capture) is still readable
//     (core/log_format.h), so the first capture survives the reset.
// Here we drive the LogWriter directly and verify the two byte streams parse and
// do not overlap in time.
#include <unity.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "core/log_format.h"
#include "core/log_writer.h"
#include "core/watchdog.h"
#include "sim/fake_sensors.h"

using namespace adis;
using namespace adis::logfmt;

void setUp() {}
void tearDown() {}

// --- stall detector ----------------------------------------------------------

void test_watchdog_not_stalled_while_fed() {
  StallDetector wd(2000);  // 2000-tick timeout
  wd.feed(1000);
  TEST_ASSERT_FALSE(wd.stalled(1000));
  TEST_ASSERT_FALSE(wd.stalled(2999));  // 1999 ticks later: still alive
  wd.feed(2500);                        // fed again before the deadline
  TEST_ASSERT_FALSE(wd.stalled(4499));
}

void test_watchdog_trips_after_timeout() {
  StallDetector wd(2000);
  wd.feed(1000);
  TEST_ASSERT_TRUE(wd.stalled(3000));  // exactly at the timeout
  TEST_ASSERT_TRUE(wd.stalled(9999));  // and beyond
  TEST_ASSERT_EQUAL_UINT64(8999, wd.sinceFeed(9999));
}

void test_watchdog_idle_before_first_feed() {
  StallDetector wd(2000);
  TEST_ASSERT_FALSE(wd.stalled(1'000'000));  // never fed -> cannot be "stalled"
  TEST_ASSERT_EQUAL_UINT64(0, wd.sinceFeed(1'000'000));
}

// --- two-readable-files-no-overlap -------------------------------------------

static std::int64_t rdI64(const std::uint8_t* p) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return static_cast<std::int64_t>(v);
}

// Walk the record area of a (possibly footer-less) capture and return the first
// and last SAMPLE timestamps. Returns the sample count found.
static int sampleTimeSpan(const std::vector<std::uint8_t>& b,
                          std::uint16_t channels, std::int64_t& first_t,
                          std::int64_t& last_t) {
  const std::size_t sample_sz = sampleRecordSize(channels);
  // Stop before a footer if one is present; otherwise walk to the end.
  std::size_t end = b.size();
  if (end >= kHeaderSize + kFooterSize &&
      std::memcmp(&b[end - kFooterSize], kFooterMagic, 4) == 0) {
    end -= kFooterSize;
  }
  std::size_t off = kHeaderSize;
  int n = 0;
  while (off < end) {
    const std::uint8_t type = b[off];
    std::size_t sz;
    if (type == static_cast<std::uint8_t>(RecordType::Sample)) {
      sz = sample_sz;
      if (off + sz > end) break;
      const std::int64_t t = rdI64(&b[off + 4]);
      if (n == 0) first_t = t;
      last_t = t;
      ++n;
    } else if (type == static_cast<std::uint8_t>(RecordType::Trigger)) {
      sz = kTriggerRecordSize;
    } else if (type == static_cast<std::uint8_t>(RecordType::TimeState)) {
      sz = kTimeStateRecordSize;
    } else {
      break;  // ran into pre-allocation padding or garbage
    }
    off += sz;
  }
  return n;
}

// Write one capture. If `finish` is false we stop without a footer (a crash /
// watchdog reset mid-capture).
static std::vector<std::uint8_t> writeCapture(std::int64_t start_us,
                                              std::uint16_t channels,
                                              bool finish) {
  sim::MemoryLogSink sink;
  sink.begin();
  LogWriter w(sink);
  HeaderInfo h;
  h.role = 4;
  h.channel_count = channels;
  h.row_rate_hz = 2000;
  h.start_utc_us = start_us;
  w.begin(h, /*preallocate=*/4096);
  const float v[2] = {1.0f, 2.0f};
  w.writeSample(start_us + 0, v, channels, 0, 0x03);
  w.writeSample(start_us + 500, v, channels, 1, 0x03);
  w.writeSample(start_us + 1000, v, channels, 2, 0x03);
  if (finish) w.finish(start_us + 1000, /*overruns=*/0);
  return sink.bytes;
}

void test_restart_yields_two_readable_nonoverlapping_files() {
  const std::uint16_t channels = 2;
  // File 0: a capture interrupted by the reset (no footer written).
  const std::int64_t t0 = 1'700'000'000'000000LL;  // UTC us
  std::vector<std::uint8_t> file0 = writeCapture(t0, channels, /*finish=*/false);
  // The board resets; wall-clock UTC keeps advancing across the reboot. The
  // re-armed node opens a FRESH file whose first sample is strictly later.
  const std::int64_t t1 = t0 + 3'000'000LL;  // ~3 s reboot gap
  std::vector<std::uint8_t> file1 = writeCapture(t1, channels, /*finish=*/true);

  // Both headers parse with a valid CRC (the footer-less file included).
  HeaderInfo h0, h1;
  bool ok0 = false, ok1 = false;
  TEST_ASSERT_TRUE(parseHeader(file0.data(), file0.size(), h0, ok0));
  TEST_ASSERT_TRUE(parseHeader(file1.data(), file1.size(), h1, ok1));
  TEST_ASSERT_TRUE(ok0);
  TEST_ASSERT_TRUE(ok1);

  // Both have readable samples.
  std::int64_t f0_first = 0, f0_last = 0, f1_first = 0, f1_last = 0;
  const int n0 = sampleTimeSpan(file0, channels, f0_first, f0_last);
  const int n1 = sampleTimeSpan(file1, channels, f1_first, f1_last);
  TEST_ASSERT_GREATER_THAN_INT(0, n0);
  TEST_ASSERT_GREATER_THAN_INT(0, n1);

  // No overlap in time: the whole of file 0 precedes the whole of file 1.
  TEST_ASSERT_TRUE(f0_last < f1_first);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_watchdog_not_stalled_while_fed);
  RUN_TEST(test_watchdog_trips_after_timeout);
  RUN_TEST(test_watchdog_idle_before_first_feed);
  RUN_TEST(test_restart_yields_two_readable_nonoverlapping_files);
  return UNITY_END();
}
