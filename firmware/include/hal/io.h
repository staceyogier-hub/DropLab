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

// Binary log sink (SD via SdFat). The core framing (core/logging.h) produces
// bytes; this writes them. Called from the drain task, never the sampling ISR
// (Rule 3).
class ILogSink {
 public:
  virtual ~ILogSink() = default;
  virtual bool begin() = 0;
  virtual bool write(const std::uint8_t* data, std::size_t len) = 0;
  virtual bool flush() = 0;
  virtual bool close() = 0;
};

}  // namespace hal
}  // namespace adis
