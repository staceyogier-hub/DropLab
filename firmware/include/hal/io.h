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
};

}  // namespace hal
}  // namespace adis
