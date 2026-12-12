// ADIS ADR firmware — hal/io.h
// Status LED and binary log sink interfaces. No Arduino, no register values.
#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {
namespace hal {

class IStatusLed {
 public:
  virtual ~IStatusLed() = default;
  virtual void set(bool on) = 0;
};

// Binary log sink (SD via SdFat). The log writer (core/log_writer.h) produces
// the framed byte stream; this writes it. Called from the drain task, never the
// sampling ISR (Rule 3).
class ILogSink {
 public:
  virtual ~ILogSink() = default;
  virtual bool begin() = 0;
  virtual bool write(const std::uint8_t* data, std::size_t len) = 0;
  virtual bool flush() = 0;
  virtual bool close() = 0;

  // Pre-allocate the file to `bytes` on arm so a power loss leaves a readable,
  // already-sized file (Rule 7 / power-loss safety). Default: not supported.
  virtual bool preallocate(std::uint64_t bytes) {
    (void)bytes;
    return true;
  }

  // Shrink the open file to the number of bytes actually written, discarding any
  // unwritten pre-allocated tail. Called by LogWriter::finish() after the footer
  // so a cleanly-closed capture ends exactly at the footer with no padding (a
  // power loss skips finish(), so that file keeps its pre-allocated tail and is
  // recovered by the converter). Default: no-op (sinks that do not pre-allocate
  // never grow a tail). Returns false only on a real truncate failure.
  virtual bool truncate() { return true; }

  // True if `path` already exists on the medium. Used before opening a new log
  // file so a fresh capture never overwrites an older one (non-destructive
  // naming). Default: false (a sink that cannot probe just uses the given name).
  virtual bool exists(const char* path) {
    (void)path;
    return false;
  }
};

}  // namespace hal
}  // namespace adis
