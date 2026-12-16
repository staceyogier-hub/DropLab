// ADIS ADR firmware — core/log_writer.h
//
// Streams the binary log format (core/log_format.h) to a hal::ILogSink:
// pre-allocates on arm, writes the header, then sample/trigger records while
// maintaining the running CRC-32 of the record area, and writes the footer on
// finish. flush() is called on a schedule by the firmware (≈1 Hz) so a power
// loss costs at most ~1 s of data and still leaves a file whose records are
// readable without a footer.
//
// Framework-free and host-testable (write to a sim::MemoryLogSink in tests).

#pragma once

#include <cstddef>
#include <cstdint>

#include "core/log_format.h"
#include "hal/io.h"

namespace adis {

class LogWriter {
 public:
  explicit LogWriter(hal::ILogSink& sink) : sink_(sink) {}

  // Pre-allocate (if preallocate_bytes > 0) and write the header. The sink must
  // already be open (sink.begin()).
  bool begin(const logfmt::HeaderInfo& h, std::uint64_t preallocate_bytes = 0);

  bool writeSample(std::int64_t t_us, const float* channels,
                   std::uint16_t channel_count, std::uint16_t seq,
                   std::uint8_t flags);
  // One TENSION channel reading with its own DRDY-edge timestamp. Counted as a
  // sample (sampleCount()), so one 5-channel frame contributes five.
  bool writeLoadSample(std::int64_t t_us, std::uint8_t channel,
                       std::uint16_t seq, float kN);
  bool writeTrigger(std::int64_t t_us, std::uint8_t source, std::uint16_t seq,
                    float value);
  // Persist a timebase state change (Rule 6): state + estimated error.
  bool writeTimeState(std::int64_t t_us, std::uint8_t state, std::uint8_t source,
                      std::int64_t est_err_us);
  // Diagnostic: worst SD write-burst time (µs) over the last flush interval and
  // how many bursts it covers. Not counted as a sample or trigger.
  bool writeWriteLatency(std::int64_t t_us, std::uint32_t max_write_us,
                         std::uint16_t burst_count);

  bool flush();

  // Write the footer (record-area CRC-32, counts incl. the ring overrun count)
  // and close the sink.
  bool finish(std::int64_t end_utc_us, std::uint64_t overrun_count);

  std::uint64_t sampleCount() const { return sample_count_; }
  std::uint64_t triggerCount() const { return trigger_count_; }
  bool open() const { return open_; }

  // Sticky record-write failure latch (Rule 4 / card-full safety). Set the
  // first time a record write to the sink fails (e.g. the SD card is full) and
  // never cleared while the file is open. drainToWriter() stops at a failed
  // write but can only report a count, so the firmware checks this to tell a
  // genuine mid-capture write failure from an empty ring, stop the capture
  // cleanly and raise a fault instead of silently logging nothing (Rule 4).
  bool writeFailed() const { return write_failed_; }

 private:
  hal::ILogSink& sink_;
  std::uint16_t channel_count_ = 0;
  std::uint32_t rec_crc_ = 0;  // running crc32 state over the record area
  std::uint64_t sample_count_ = 0;
  std::uint64_t trigger_count_ = 0;
  bool open_ = false;
  bool write_failed_ = false;
};

}  // namespace adis
