// ADIS ADR firmware — core/console_parser.h
//
// Pure parser for the USB-serial maintenance console (Rule 1 — no networking).
// Splitting the line tokeniser + command table out of the Arduino Stream glue
// (app/serial_console) keeps the whole command grammar framework-free and
// host-unit-tested (Rule 9); app/serial_console just reads a line and dispatches
// on the ParsedCommand this returns.
//
// Grammar:
//   help | status | role | selftest | arm | disarm | mark | ls | version
//   id <NAME>            set/show the node id
//   dump <FILE>          stream a logged file over the console
//   cal [show]           show calibration
//   cal zero <CH>        capture the current raw count as channel CH's zero
//   cal set <CH> <KN_PER_COUNT>   set channel CH's scale

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {

enum class ConsoleCmd : std::uint8_t {
  Unknown = 0,
  Empty,
  Help,
  Status,
  Id,
  Role,
  Selftest,
  Arm,
  Disarm,
  Mark,
  CalShow,
  CalZero,
  CalSet,
  Ls,
  Dump,
  Version,
};

struct ParsedCommand {
  ConsoleCmd cmd = ConsoleCmd::Unknown;
  char text[33] = {0};    // string argument: node id (Id) or filename (Dump)
  int channel = -1;       // channel argument (CalZero / CalSet)
  float value = 0.0f;     // kN_per_count (CalSet)
  bool has_value = false; // a numeric value was supplied (CalSet)
};

// Parse one console line. Never allocates; copies only what it needs.
ParsedCommand parseConsoleLine(const char* line);

// Human-readable name for logging / help.
const char* consoleCmdName(ConsoleCmd cmd);

}  // namespace adis
