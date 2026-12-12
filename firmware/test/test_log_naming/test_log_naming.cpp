// Host unit tests for log file naming + the finish()-truncates-tail behaviour
// (open question #10: non-destructive naming + tail recovery).
//
//  * formatLogName() builds "<id>_<index>.BIN", sanitises the id, falls back to
//    ADRLOG, caps the id at 16 chars, and fails cleanly on a short buffer.
//  * nextFreeIndex() returns the first index whose name is free, skipping
//    existing files so a reset or wrap can never pick an occupied name.
//  * LogWriter::finish() calls sink.truncate() once, AFTER the footer, so a
//    cleanly-closed capture ends exactly at the footer (the real SdLogSink then
//    drops the unwritten pre-allocated tail; a power loss skips finish(), so
//    that file keeps its tail and the converter recovers it).
#include <unity.h>

#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "core/log_format.h"
#include "core/log_naming.h"
#include "core/log_writer.h"
#include "hal/io.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// ---- formatLogName --------------------------------------------------------

void test_format_basic_and_zero_pad() {
  char b[lognaming::kMaxLogNameLen];
  TEST_ASSERT_GREATER_THAN_UINT(0, lognaming::formatLogName(b, sizeof b, "TENSION", 0));
  TEST_ASSERT_EQUAL_STRING("TENSION_000000.BIN", b);
  lognaming::formatLogName(b, sizeof b, "LOAD-CT", 42);
  TEST_ASSERT_EQUAL_STRING("LOAD-CT_000042.BIN", b);
}

void test_format_sanitises_unsafe_chars() {
  char b[lognaming::kMaxLogNameLen];
  lognaming::formatLogName(b, sizeof b, "BAD/ID .x", 1);
  TEST_ASSERT_EQUAL_STRING("BAD_ID__x_000001.BIN", b);  // '/', ' ', '.' -> '_'
}

void test_format_empty_and_null_fall_back() {
  char b[lognaming::kMaxLogNameLen];
  lognaming::formatLogName(b, sizeof b, "", 7);
  TEST_ASSERT_EQUAL_STRING("ADRLOG_000007.BIN", b);
  lognaming::formatLogName(b, sizeof b, nullptr, 7);
  TEST_ASSERT_EQUAL_STRING("ADRLOG_000007.BIN", b);
}

void test_format_caps_id_at_sixteen() {
  char b[lognaming::kMaxLogNameLen];
  lognaming::formatLogName(b, sizeof b, "ABCDEFGHIJKLMNOPQRST", 0);  // 20 chars
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOP_000000.BIN", b);        // first 16
}

void test_format_rejects_short_buffer() {
  char b[8];
  TEST_ASSERT_EQUAL_UINT(0, lognaming::formatLogName(b, sizeof b, "TENSION", 0));
  TEST_ASSERT_EQUAL_UINT(0, std::strlen(b));  // left empty, never a partial name
}

// ---- nextFreeIndex --------------------------------------------------------

void test_next_free_returns_start_when_free() {
  std::set<std::string> present;  // empty card
  auto exists = [&](const char* p) { return present.count(p) != 0; };
  std::uint32_t used = 999;
  TEST_ASSERT_TRUE(lognaming::nextFreeIndex("TENSION", 5, exists, 1000, &used));
  TEST_ASSERT_EQUAL_UINT32(5, used);
}

void test_next_free_skips_existing() {
  std::set<std::string> present = {"TENSION_000005.BIN", "TENSION_000006.BIN"};
  auto exists = [&](const char* p) { return present.count(p) != 0; };
  std::uint32_t used = 0;
  TEST_ASSERT_TRUE(lognaming::nextFreeIndex("TENSION", 5, exists, 1000, &used));
  TEST_ASSERT_EQUAL_UINT32(7, used);  // 5 and 6 taken -> 7
}

void test_next_free_is_per_id() {
  // A different node id at the same index does not count as taken.
  std::set<std::string> present = {"TENSION_000005.BIN"};
  auto exists = [&](const char* p) { return present.count(p) != 0; };
  std::uint32_t used = 0;
  TEST_ASSERT_TRUE(lognaming::nextFreeIndex("CANOPY", 5, exists, 1000, &used));
  TEST_ASSERT_EQUAL_UINT32(5, used);
}

void test_next_free_respects_budget() {
  // Every index in the scan window is occupied -> no free slot, returns false
  // (the firmware then raises a fault rather than overwrite).
  auto exists = [&](const char*) { return true; };
  std::uint32_t used = 123;
  TEST_ASSERT_FALSE(lognaming::nextFreeIndex("TENSION", 0, exists, 16, &used));
}

// ---- finish() truncates the pre-allocated tail ----------------------------

// Spy sink: records writes, the pre-allocation size, and when truncate() is
// called relative to the bytes written.
class TruncSpySink : public hal::ILogSink {
 public:
  bool begin() override { open_ = true; return true; }
  bool write(const std::uint8_t* d, std::size_t n) override {
    if (!open_) return false;
    bytes.insert(bytes.end(), d, d + n);
    return true;
  }
  bool flush() override { return open_; }
  bool close() override { open_ = false; return true; }
  bool preallocate(std::uint64_t n) override { prealloc = n; return true; }
  bool truncate() override {
    ++truncs;
    bytes_at_truncate = bytes.size();
    return true;
  }
  std::vector<std::uint8_t> bytes;
  std::uint64_t prealloc = 0;
  int truncs = 0;
  std::size_t bytes_at_truncate = 0;
  bool open_ = false;
};

static logfmt::HeaderInfo makeHeader(std::uint16_t channels) {
  logfmt::HeaderInfo h;
  h.role = 4;
  h.channel_count = channels;
  h.row_rate_hz = 2000;
  return h;
}

void test_finish_truncates_once_after_footer() {
  const std::uint16_t channels = 1;
  TruncSpySink sink;
  LogWriter w(sink);
  TEST_ASSERT_TRUE(sink.begin());
  TEST_ASSERT_TRUE(w.begin(makeHeader(channels), /*prealloc=*/100000));
  TEST_ASSERT_EQUAL_UINT64(100000, sink.prealloc);  // pre-allocated on arm

  const float ch[1] = {1.5f};
  for (int i = 0; i < 10; ++i)
    TEST_ASSERT_TRUE(w.writeSample(i * 500, ch, channels, static_cast<std::uint16_t>(i), 0));

  TEST_ASSERT_EQUAL_INT(0, sink.truncs);  // NOT truncated mid-capture
  const std::size_t before_footer = sink.bytes.size();

  TEST_ASSERT_TRUE(w.finish(/*end_utc_us=*/5000, /*overruns=*/0));

  TEST_ASSERT_EQUAL_INT(1, sink.truncs);  // truncated exactly once, on finish()
  // The footer was written before the truncate, and the truncate saw the full
  // file (header + records + footer) — i.e. it shrinks to the real end, not
  // before the footer.
  TEST_ASSERT_GREATER_THAN_UINT(before_footer, sink.bytes_at_truncate);
  TEST_ASSERT_EQUAL_UINT(sink.bytes.size(), sink.bytes_at_truncate);
  // File ends with a valid footer (magic "ADRF").
  TEST_ASSERT_TRUE(sink.bytes.size() >= logfmt::kFooterSize);
  const std::uint8_t* f = sink.bytes.data() + sink.bytes.size() - logfmt::kFooterSize;
  TEST_ASSERT_EQUAL_UINT8('A', f[0]);
  TEST_ASSERT_EQUAL_UINT8('D', f[1]);
  TEST_ASSERT_EQUAL_UINT8('R', f[2]);
  TEST_ASSERT_EQUAL_UINT8('F', f[3]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_format_basic_and_zero_pad);
  RUN_TEST(test_format_sanitises_unsafe_chars);
  RUN_TEST(test_format_empty_and_null_fall_back);
  RUN_TEST(test_format_caps_id_at_sixteen);
  RUN_TEST(test_format_rejects_short_buffer);
  RUN_TEST(test_next_free_returns_start_when_free);
  RUN_TEST(test_next_free_skips_existing);
  RUN_TEST(test_next_free_is_per_id);
  RUN_TEST(test_next_free_respects_budget);
  RUN_TEST(test_finish_truncates_once_after_footer);
  return UNITY_END();
}
