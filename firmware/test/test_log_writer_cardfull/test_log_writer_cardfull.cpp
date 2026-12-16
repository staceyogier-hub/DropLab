// Host unit tests for the LogWriter card-full / SD-write-failure latch
// (core/log_writer.h writeFailed()).
//
// Why this exists (Rule 4): Sampler::drainToWriter() stops at a failed record
// write but can only return a count, so the firmware cannot tell a genuine
// mid-capture write failure (a full SD card) from an empty ring by the count
// alone. Without a sticky failure signal on the writer, a capture would run on
// writing nothing. These tests pin that:
//   * a record write that the sink rejects latches writeFailed() true;
//   * the writer stays open() after the failure, so the caller can finish/close
//     the file cleanly and raise a fault (what src/main.cpp now does);
//   * the latch is sticky and is clear for a capture that never fails.
#include <unity.h>

#include <cstdint>
#include <vector>

#include "core/log_format.h"
#include "core/log_writer.h"
#include "hal/io.h"

using namespace adis;

void setUp() {}
void tearDown() {}

// A sink that accepts writes until `budget` bytes have been written, then fails
// every subsequent write — exactly how SdFat reports a full card.
class BudgetSink : public hal::ILogSink {
 public:
  explicit BudgetSink(std::uint64_t budget) : budget_(budget) {}
  bool begin() override { open_ = true; return true; }
  bool write(const std::uint8_t* data, std::size_t len) override {
    if (!open_) return false;
    if (budget_ != 0 && written_ + len > budget_) return false;  // card full
    bytes.insert(bytes.end(), data, data + len);
    written_ += len;
    return true;
  }
  bool flush() override { return open_; }
  bool close() override { open_ = false; return true; }

  std::vector<std::uint8_t> bytes;
  std::uint64_t written_ = 0;
  std::uint64_t budget_ = 0;
  bool open_ = false;
};

static logfmt::HeaderInfo makeHeader(std::uint16_t channels) {
  logfmt::HeaderInfo h;
  h.role = 4;
  h.channel_count = channels;
  h.row_rate_hz = 2000;
  return h;
}

// A record write the sink rejects must latch writeFailed(), and the writer must
// stay open so the caller can stop the capture cleanly.
void test_write_failure_latches_and_stays_open() {
  const std::uint16_t channels = 5;
  const std::size_t rec = logfmt::sampleRecordSize(channels);
  // Room for the header + exactly 4 sample records, then full.
  BudgetSink sink(logfmt::kHeaderSize + 4 * rec);
  LogWriter w(sink);

  TEST_ASSERT_TRUE(sink.begin());
  TEST_ASSERT_TRUE(w.begin(makeHeader(channels)));  // header fits
  TEST_ASSERT_FALSE(w.writeFailed());               // nothing failed yet

  const float ch[5] = {1, 2, 3, 4, 5};
  bool saw_failure = false;
  for (int i = 0; i < 20; ++i) {
    const bool ok = w.writeSample(i * 500, ch, channels, static_cast<std::uint16_t>(i), 0);
    if (!ok) { saw_failure = true; break; }
  }
  TEST_ASSERT_TRUE(saw_failure);        // the sink filled up
  TEST_ASSERT_TRUE(w.writeFailed());    // ... and the writer latched it
  TEST_ASSERT_TRUE(w.open());           // ... but is still open for a clean stop
  TEST_ASSERT_EQUAL_UINT64(4, w.sampleCount());  // only the ones that fit were counted
}

// The latch is sticky: once set it stays set even if later calls are made.
void test_write_failure_latch_is_sticky() {
  const std::uint16_t channels = 1;
  BudgetSink sink(logfmt::kHeaderSize + logfmt::sampleRecordSize(channels));
  LogWriter w(sink);
  TEST_ASSERT_TRUE(sink.begin());
  TEST_ASSERT_TRUE(w.begin(makeHeader(channels)));

  const float ch[1] = {1.0f};
  TEST_ASSERT_TRUE(w.writeSample(0, ch, channels, 0, 0));   // the one that fits
  TEST_ASSERT_FALSE(w.writeFailed());
  TEST_ASSERT_FALSE(w.writeSample(500, ch, channels, 1, 0)); // overflows
  TEST_ASSERT_TRUE(w.writeFailed());
  // A trigger write after the failure also fails, and the latch stays set.
  TEST_ASSERT_FALSE(w.writeTrigger(1000, 1, 0, 3.0f));
  TEST_ASSERT_TRUE(w.writeFailed());
}

// A capture that never exceeds the card never latches a failure.
void test_clean_capture_never_latches() {
  const std::uint16_t channels = 3;
  BudgetSink sink(0);  // unlimited
  LogWriter w(sink);
  TEST_ASSERT_TRUE(sink.begin());
  TEST_ASSERT_TRUE(w.begin(makeHeader(channels)));
  const float ch[3] = {1, 2, 3};
  for (int i = 0; i < 100; ++i)
    TEST_ASSERT_TRUE(w.writeSample(i * 500, ch, channels, static_cast<std::uint16_t>(i), 0));
  TEST_ASSERT_TRUE(w.finish(0, 0));
  TEST_ASSERT_FALSE(w.writeFailed());
}

// begin() reports a header that does not fit (card full at arm) as failure.
void test_begin_fails_when_header_does_not_fit() {
  BudgetSink sink(logfmt::kHeaderSize - 1);  // cannot even hold the header
  LogWriter w(sink);
  TEST_ASSERT_TRUE(sink.begin());
  TEST_ASSERT_FALSE(w.begin(makeHeader(5)));  // main.cpp refuses to arm on this
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_write_failure_latches_and_stays_open);
  RUN_TEST(test_write_failure_latch_is_sticky);
  RUN_TEST(test_clean_capture_never_latches);
  RUN_TEST(test_begin_fails_when_header_does_not_fit);
  return UNITY_END();
}
