// ADIS ADR firmware — drivers/sd_log_sink.h
//
// Concrete hal::ILogSink backed by the Teensy 4.1 built-in SDIO socket via
// SdFat (pinned in platformio.ini). The SdFat objects are kept in the .cpp so
// this header stays free of SdFat/Arduino includes. Teensy-only (not compiled
// for the native env).

#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/io.h"

namespace adis {
namespace drivers {

class SdLogSink : public hal::ILogSink {
 public:
  explicit SdLogSink(const char* path) : path_(path) {}

  bool begin() override;                                      // mount + open
  bool write(const std::uint8_t* data, std::size_t len) override;
  bool flush() override;
  bool close() override;
  bool preallocate(std::uint64_t bytes) override;             // on arm (Rule 7)

 private:
  const char* path_;
};

}  // namespace drivers
}  // namespace adis
