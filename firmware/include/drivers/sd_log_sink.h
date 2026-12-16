// ADIS ADR firmware — drivers/sd_log_sink.h
//
// Concrete hal::ILogSink backed by the Teensy 4.1 built-in SDIO socket via
// SdFat (pinned in platformio.ini). The SdFat objects are kept in the .cpp so
// this header stays free of SdFat/Arduino includes. Teensy-only (not compiled
// for the native env).
//
// The card is mounted once (begin()); each capture opens a fresh file with
// openPath() so a watchdog restart writes a new file instead of overwriting the
// previous one (Rule 4 / power-loss safety). freeBytes()/listFiles()/dumpFile()
// back the console `status`, `ls` and `dump` commands.

#pragma once

#include <cstddef>
#include <cstdint>

#include "hal/io.h"

class Print;  // Arduino

namespace adis {
namespace drivers {

class SdLogSink : public hal::ILogSink {
 public:
  SdLogSink() = default;

  bool begin() override;             // mount the card (idempotent)
  bool openPath(const char* path);   // create a NEW capture file, O_EXCL (mounts first)
  bool write(const std::uint8_t* data, std::size_t len) override;
  bool flush() override;
  bool close() override;
  bool preallocate(std::uint64_t bytes) override;  // on arm (Rule 7)
  bool truncate() override;          // shrink to written length on finish()
  bool exists(const char* path) override;  // probe before opening a new file

  bool mounted() const { return mounted_; }
  std::uint64_t freeBytes();                 // for `status`
  void listFiles(Print& out);                // for `ls`
  bool dumpFile(const char* path, Print& out);  // for `dump <file>`

  // Read a small text file (the SD calibration file, Rule 8) into buf, NUL
  // terminated. Returns bytes read (0 if absent / empty / no card).
  std::size_t readFile(const char* path, char* buf, std::size_t cap);

  // Append one line (a trailing '\n' is added) to a text file, creating it if
  // needed and sync-ing after each line. Backs the Sync Master event log (every
  // command / reply / state change written with a UTC time — trial evidence).
  // Opens its own handle so it does not disturb a capture file. Returns false if
  // there is no card or the write failed.
  bool appendLine(const char* path, const char* line);

 private:
  bool mounted_ = false;
};

}  // namespace drivers
}  // namespace adis
