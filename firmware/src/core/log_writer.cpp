// ADIS ADR firmware — core/log_writer.cpp
#include "core/log_writer.h"

namespace adis {

bool LogWriter::begin(const logfmt::HeaderInfo& h,
                      std::uint64_t preallocate_bytes) {
  if (preallocate_bytes > 0 && !sink_.preallocate(preallocate_bytes)) {
    // Pre-allocation is best-effort; a sink that cannot pre-allocate still logs.
  }
  std::uint8_t buf[logfmt::kHeaderSize];
  const std::size_t n = logfmt::serialiseHeader(h, buf, sizeof(buf));
  if (n != logfmt::kHeaderSize) return false;
  if (!sink_.write(buf, n)) return false;
  channel_count_ = h.channel_count;
  rec_crc_ = logfmt::crc32_init();
  sample_count_ = 0;
  trigger_count_ = 0;
  write_failed_ = false;
  open_ = true;
  return sink_.flush();
}

bool LogWriter::writeSample(std::int64_t t_us, const float* channels,
                            std::uint16_t channel_count, std::uint16_t seq,
                            std::uint8_t flags) {
  if (!open_) return false;
  std::uint8_t buf[logfmt::sampleRecordSize(logfmt::kMaxChannels)];
  const std::size_t n =
      logfmt::serialiseSample(t_us, channels, channel_count, seq, flags, buf,
                              sizeof(buf));
  if (n == 0 || !sink_.write(buf, n)) {
    write_failed_ = true;
    return false;
  }
  rec_crc_ = logfmt::crc32_update(rec_crc_, buf, n);
  ++sample_count_;
  return true;
}

bool LogWriter::writeLoadSample(std::int64_t t_us, std::uint8_t channel,
                                std::uint16_t seq, float kN) {
  if (!open_) return false;
  std::uint8_t buf[logfmt::kLoadSampleRecordSize];
  const std::size_t n =
      logfmt::serialiseLoadSample(t_us, channel, seq, kN, buf, sizeof(buf));
  if (n == 0 || !sink_.write(buf, n)) {
    write_failed_ = true;
    return false;
  }
  rec_crc_ = logfmt::crc32_update(rec_crc_, buf, n);
  ++sample_count_;
  return true;
}

bool LogWriter::writeTrigger(std::int64_t t_us, std::uint8_t source,
                             std::uint16_t seq, float value) {
  if (!open_) return false;
  std::uint8_t buf[logfmt::kTriggerRecordSize];
  const std::size_t n =
      logfmt::serialiseTrigger(t_us, source, seq, value, buf, sizeof(buf));
  if (n == 0 || !sink_.write(buf, n)) {
    write_failed_ = true;
    return false;
  }
  rec_crc_ = logfmt::crc32_update(rec_crc_, buf, n);
  ++trigger_count_;
  return true;
}

bool LogWriter::writeTimeState(std::int64_t t_us, std::uint8_t state,
                               std::uint8_t source, std::int64_t est_err_us) {
  if (!open_) return false;
  std::uint8_t buf[logfmt::kTimeStateRecordSize];
  const std::size_t n = logfmt::serialiseTimeState(t_us, state, source,
                                                    est_err_us, buf, sizeof(buf));
  if (n == 0 || !sink_.write(buf, n)) {
    write_failed_ = true;
    return false;
  }
  rec_crc_ = logfmt::crc32_update(rec_crc_, buf, n);
  return true;
}

bool LogWriter::writeWriteLatency(std::int64_t t_us, std::uint32_t max_write_us,
                                  std::uint16_t burst_count) {
  if (!open_) return false;
  std::uint8_t buf[logfmt::kWriteLatencyRecordSize];
  const std::size_t n = logfmt::serialiseWriteLatency(t_us, max_write_us,
                                                       burst_count, buf,
                                                       sizeof(buf));
  if (n == 0 || !sink_.write(buf, n)) {
    write_failed_ = true;
    return false;
  }
  rec_crc_ = logfmt::crc32_update(rec_crc_, buf, n);
  return true;
}

bool LogWriter::flush() { return sink_.flush(); }

bool LogWriter::finish(std::int64_t end_utc_us, std::uint64_t overrun_count) {
  if (!open_) return false;
  logfmt::FooterInfo f;
  f.sample_count = sample_count_;
  f.overrun_count = overrun_count;
  f.trigger_count = trigger_count_;
  f.end_utc_us = end_utc_us;
  f.record_area_crc32 = logfmt::crc32_final(rec_crc_);
  std::uint8_t buf[logfmt::kFooterSize];
  const std::size_t n = logfmt::serialiseFooter(f, buf, sizeof(buf));
  if (n != logfmt::kFooterSize) return false;
  bool ok = sink_.write(buf, n) && sink_.flush();
  // Shrink the file to the bytes actually written so a cleanly-closed capture
  // ends exactly at the footer, discarding the unwritten pre-allocated tail. A
  // power loss skips finish(), so that file keeps its tail and is recovered by
  // the converter (adr2csv stops at the padding). A truncate failure is folded
  // into the return but is non-fatal: the footer is already written and the
  // converter still salvages the records.
  ok = sink_.truncate() && ok;
  sink_.close();
  open_ = false;
  return ok;
}

}  // namespace adis
