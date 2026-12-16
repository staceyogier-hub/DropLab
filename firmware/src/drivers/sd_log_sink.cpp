// ADIS ADR firmware — drivers/sd_log_sink.cpp
//
// Verified against SdFat 2.3.1 sources in .pio/libdeps (Rule 11): SdFs::begin
// (SdioConfig), freeClusterCount()/bytesPerCluster()/ls(print_t*, LS_SIZE),
// exists(path); FsFile::open(path, oflag), write(buf,count), sync()/flush(),
// close(), preAllocate(uint64), truncate() (sets fileSize = current position),
// read(buf,count), operator bool()/isOpen(); oflags and LS_SIZE in
// common/FsApiConstants.h.
#include "drivers/sd_log_sink.h"

#if defined(ARDUINO)

#include <SdFat.h>

#include <cstring>

namespace adis {
namespace drivers {
namespace {
// One SD per node; a single FS + current-capture file instance suffices.
SdFs g_sd;
FsFile g_file;
}  // namespace

bool SdLogSink::begin() {
  if (mounted_) return true;
  mounted_ = g_sd.begin(SdioConfig(FIFO_SDIO));
  return mounted_;
}

// Create a NEW capture file. O_EXCL means open fails if the name already exists,
// so a fresh capture can NEVER truncate an older one (the caller picks a free
// index with lognaming::nextFreeIndex first; O_EXCL is the belt-and-braces).
bool SdLogSink::openPath(const char* path) {
  if (!mounted_ && !begin()) return false;
  if (g_file) g_file.close();
  return g_file.open(path, O_WRONLY | O_CREAT | O_EXCL);
}

bool SdLogSink::write(const std::uint8_t* data, std::size_t len) {
  return g_file.write(data, len) == len;
}

bool SdLogSink::flush() {
  g_file.flush();
  return true;
}

bool SdLogSink::close() {
  if (g_file) g_file.close();
  return true;
}

// FsFile::preAllocate(uint64_t) reserves a contiguous extent so the on-impact
// file is already sized and a power loss still leaves a readable file (Rule 7).
bool SdLogSink::preallocate(std::uint64_t bytes) {
  if (bytes == 0) return true;
  return g_file.preAllocate(bytes);
}

// FsFile::truncate() sets the file size to the current write position, freeing
// the unwritten pre-allocated tail. Called from LogWriter::finish() after the
// footer so a cleanly-closed capture ends exactly at the footer (no padding).
bool SdLogSink::truncate() {
  if (!g_file) return true;  // nothing open -> nothing to shrink
  return g_file.truncate();
}

bool SdLogSink::exists(const char* path) {
  if (!mounted_ && !begin()) return false;
  return g_sd.exists(path);
}

std::uint64_t SdLogSink::freeBytes() {
  if (!mounted_) return 0;
  return static_cast<std::uint64_t>(g_sd.freeClusterCount()) *
         g_sd.bytesPerCluster();
}

void SdLogSink::listFiles(Print& out) {
  if (!mounted_) {
    out.println("no card");
    return;
  }
  g_sd.ls(&out, LS_SIZE);
}

bool SdLogSink::dumpFile(const char* path, Print& out) {
  if (!mounted_) return false;
  FsFile f;
  if (!f.open(path, O_RDONLY)) return false;
  std::uint8_t buf[256];
  int n;
  while ((n = f.read(buf, sizeof buf)) > 0) {
    out.write(buf, static_cast<std::size_t>(n));
  }
  f.close();
  return true;
}

std::size_t SdLogSink::readFile(const char* path, char* buf, std::size_t cap) {
  if (!mounted_ || cap == 0) return 0;
  FsFile f;
  if (!f.open(path, O_RDONLY)) return 0;
  const int n = f.read(buf, cap - 1);
  f.close();
  if (n <= 0) return 0;
  buf[n] = '\0';
  return static_cast<std::size_t>(n);
}

// O_APPEND / O_WRONLY / O_CREAT are SdFat oflags (common/FsApiConstants.h). A
// separate FsFile handle keeps this off the current-capture file.
bool SdLogSink::appendLine(const char* path, const char* line) {
  if (!mounted_ && !begin()) return false;
  FsFile f;
  if (!f.open(path, O_WRONLY | O_CREAT | O_APPEND)) return false;
  const std::size_t n = std::strlen(line);
  bool ok = (f.write(reinterpret_cast<const std::uint8_t*>(line), n) == n);
  ok = (f.write(reinterpret_cast<const std::uint8_t*>("\n"), 1) == 1) && ok;
  f.sync();
  f.close();
  return ok;
}

}  // namespace drivers
}  // namespace adis

#endif  // ARDUINO
