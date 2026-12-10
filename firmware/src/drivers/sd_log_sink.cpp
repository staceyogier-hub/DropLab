// ADIS ADR firmware — drivers/sd_log_sink.cpp
//
// Verified against SdFat 2.3.1 sources in .pio/libdeps (Rule 11): SdFs::begin
// (SdioConfig), FsFile::open(path, oflag), FsFile::write(buf,count),
// FsFile::sync()/flush(), FsFile::close(); oflags in common/FsApiConstants.h.
#include "drivers/sd_log_sink.h"

#if defined(ARDUINO)

#include <SdFat.h>

namespace adis {
namespace drivers {
namespace {
// One SD per node; a single FS/file instance suffices.
SdFs g_sd;
FsFile g_file;
}  // namespace

bool SdLogSink::begin() {
  if (!g_sd.begin(SdioConfig(FIFO_SDIO))) return false;
  return g_file.open(path_, O_WRONLY | O_CREAT | O_TRUNC);
}

bool SdLogSink::write(const std::uint8_t* data, std::size_t len) {
  return g_file.write(data, len) == len;
}

bool SdLogSink::flush() {
  g_file.flush();
  return true;
}

bool SdLogSink::close() {
  g_file.close();
  return true;
}

// FsFile::preAllocate(uint64_t) reserves a contiguous extent so the on-impact
// file is already sized and a power loss still leaves a readable file (Rule 7).
// Verified against SdFat 2.3.1 sources in .pio/libdeps.
bool SdLogSink::preallocate(std::uint64_t bytes) {
  if (bytes == 0) return true;
  return g_file.preAllocate(bytes);
}

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
