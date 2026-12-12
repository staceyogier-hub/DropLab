// ADIS ADR firmware — app/serial_console.h
//
// USB-serial maintenance console (no networking — Rule 1). Non-blocking line
// reader over an Arduino Stream. The grammar lives in the framework-free,
// host-tested core/console_parser.h; this class only buffers a line and hands
// the parsed command to a handler, which carries out the action and prints to
// the same Stream. Fixed line buffer, no String, no blocking reads (Rule 3).

#pragma once

#include <cstddef>

#include "core/console_parser.h"

class Stream;  // Arduino

namespace adis {

class IConsoleHandler {
 public:
  virtual ~IConsoleHandler() = default;
  // Carry out a parsed command, printing any response to `out`.
  virtual void onCommand(const ParsedCommand& cmd, Stream& out) = 0;
};

class SerialConsole {
 public:
  SerialConsole(Stream& io, IConsoleHandler& handler)
      : io_(io), handler_(handler) {}

  void begin();
  void poll();  // read any available chars; dispatch on end-of-line

 private:
  void dispatch();

  static constexpr std::size_t kLineMax = 48;
  Stream& io_;
  IConsoleHandler& handler_;
  char line_[kLineMax] = {0};
  std::size_t len_ = 0;
};

}  // namespace adis
