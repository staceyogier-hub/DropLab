// ADIS ADR firmware — app/serial_console.cpp
#include "app/serial_console.h"

#include <Arduino.h>

namespace adis {

void SerialConsole::begin() {
  len_ = 0;
  line_[0] = '\0';
  io_.println(F("ADIS ADR console ready — type 'help'"));
}

void SerialConsole::poll() {
  while (io_.available() > 0) {
    const int c = io_.read();
    if (c < 0) break;
    if (c == '\r') continue;
    if (c == '\n') {
      line_[len_] = '\0';
      dispatch();
      len_ = 0;
      continue;
    }
    if (len_ < kLineMax - 1) {
      line_[len_++] = static_cast<char>(c);
    }
    // Overlong lines are truncated at kLineMax-1; the tail is ignored until EOL.
  }
}

void SerialConsole::dispatch() {
  const ParsedCommand cmd = parseConsoleLine(line_);
  handler_.onCommand(cmd, io_);
}

}  // namespace adis
