// ADIS ADR firmware — app/serial_console.cpp
#include "app/serial_console.h"

#include <Arduino.h>

#include <cstring>

namespace adis {

void SerialConsole::begin() {
  len_ = 0;
  line_[0] = '\0';
  io_.println(F("ADIS ADR console: arm | disarm | mark | status | help"));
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
  if (len_ == 0) return;
  if (std::strcmp(line_, "arm") == 0) {
    handler_.onArm();
    io_.println(F("armed"));
  } else if (std::strcmp(line_, "disarm") == 0) {
    handler_.onDisarm();
    io_.println(F("disarmed"));
  } else if (std::strcmp(line_, "mark") == 0) {
    handler_.onManualMark();
    io_.println(F("mark"));
  } else if (std::strcmp(line_, "status") == 0) {
    handler_.onStatus();
  } else if (std::strcmp(line_, "help") == 0) {
    io_.println(F("commands: arm | disarm | mark | status | help"));
  } else {
    io_.print(F("unknown command: "));
    io_.println(line_);
  }
}

}  // namespace adis
