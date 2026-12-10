// ADIS ADR firmware — app/serial_console.h
//
// USB-serial maintenance console (no networking — Rule 1). Non-blocking line
// reader over an Arduino Stream, dispatching simple commands to a handler.
// Fixed line buffer, no String and no blocking reads (Rule 3).
//
// SKELETON: the command set is minimal (arm / disarm / mark / status / help);
// extend once the application control flow is settled.

#pragma once

#include <cstddef>

class Stream;  // Arduino

namespace adis {

class IConsoleHandler {
 public:
  virtual ~IConsoleHandler() = default;
  virtual void onArm() = 0;
  virtual void onDisarm() = 0;
  virtual void onManualMark() = 0;
  virtual void onStatus() = 0;
};

class SerialConsole {
 public:
  SerialConsole(Stream& io, IConsoleHandler& handler)
      : io_(io), handler_(handler) {}

  void begin();
  void poll();  // read any available chars; dispatch on end-of-line

 private:
  void dispatch();

  static constexpr std::size_t kLineMax = 32;
  Stream& io_;
  IConsoleHandler& handler_;
  char line_[kLineMax] = {0};
  std::size_t len_ = 0;
};

}  // namespace adis
