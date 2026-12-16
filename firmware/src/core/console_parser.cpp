// ADIS ADR firmware — core/console_parser.cpp
#include "core/console_parser.h"

#include <cstdlib>
#include <cstring>

namespace adis {
namespace {

// Copy the `idx`-th whitespace-delimited token of `s` into out[cap] (NUL
// terminated). Returns the token length, or 0 if there is no such token.
std::size_t token(const char* s, int idx, char* out, std::size_t cap) {
  out[0] = '\0';
  const char* p = s;
  for (int i = 0;; ++i) {
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '\0') return 0;
    const char* start = p;
    while (*p && *p != ' ' && *p != '\t') ++p;
    std::size_t len = static_cast<std::size_t>(p - start);
    if (i == idx) {
      if (len >= cap) len = cap - 1;
      std::memcpy(out, start, len);
      out[len] = '\0';
      return len;
    }
  }
}

inline bool eq(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

}  // namespace

ParsedCommand parseConsoleLine(const char* line) {
  ParsedCommand pc;
  if (!line) {
    pc.cmd = ConsoleCmd::Empty;
    return pc;
  }
  char t0[16];
  if (token(line, 0, t0, sizeof t0) == 0) {
    pc.cmd = ConsoleCmd::Empty;
    return pc;
  }

  if (eq(t0, "help")) {
    pc.cmd = ConsoleCmd::Help;
  } else if (eq(t0, "status")) {
    pc.cmd = ConsoleCmd::Status;
  } else if (eq(t0, "role")) {
    pc.cmd = ConsoleCmd::Role;
  } else if (eq(t0, "selftest")) {
    pc.cmd = ConsoleCmd::Selftest;
  } else if (eq(t0, "arm")) {
    pc.cmd = ConsoleCmd::Arm;
  } else if (eq(t0, "disarm")) {
    pc.cmd = ConsoleCmd::Disarm;
  } else if (eq(t0, "mark")) {
    pc.cmd = ConsoleCmd::Mark;
  } else if (eq(t0, "ls")) {
    pc.cmd = ConsoleCmd::Ls;
  } else if (eq(t0, "version")) {
    pc.cmd = ConsoleCmd::Version;
  } else if (eq(t0, "id")) {
    pc.cmd = ConsoleCmd::Id;
    token(line, 1, pc.text, sizeof pc.text);  // may be empty => show current
  } else if (eq(t0, "dump")) {
    pc.cmd = ConsoleCmd::Dump;
    token(line, 1, pc.text, sizeof pc.text);
  } else if (eq(t0, "cal")) {
    char sub[8];
    token(line, 1, sub, sizeof sub);
    if (sub[0] == '\0' || eq(sub, "show")) {
      pc.cmd = ConsoleCmd::CalShow;
    } else if (eq(sub, "zero")) {
      char a[12];
      if (token(line, 2, a, sizeof a)) {
        pc.cmd = ConsoleCmd::CalZero;
        pc.channel = std::atoi(a);
      } else {
        pc.cmd = ConsoleCmd::Unknown;
      }
    } else if (eq(sub, "set")) {
      char a[12], b[24];
      if (token(line, 2, a, sizeof a) && token(line, 3, b, sizeof b)) {
        pc.cmd = ConsoleCmd::CalSet;
        pc.channel = std::atoi(a);
        pc.value = static_cast<float>(std::atof(b));
        pc.has_value = true;
      } else {
        pc.cmd = ConsoleCmd::Unknown;
      }
    } else {
      pc.cmd = ConsoleCmd::Unknown;
    }
  } else {
    pc.cmd = ConsoleCmd::Unknown;
  }
  return pc;
}

const char* consoleCmdName(ConsoleCmd cmd) {
  switch (cmd) {
    case ConsoleCmd::Unknown:  return "unknown";
    case ConsoleCmd::Empty:    return "empty";
    case ConsoleCmd::Help:     return "help";
    case ConsoleCmd::Status:   return "status";
    case ConsoleCmd::Id:       return "id";
    case ConsoleCmd::Role:     return "role";
    case ConsoleCmd::Selftest: return "selftest";
    case ConsoleCmd::Arm:      return "arm";
    case ConsoleCmd::Disarm:   return "disarm";
    case ConsoleCmd::Mark:     return "mark";
    case ConsoleCmd::CalShow:  return "cal show";
    case ConsoleCmd::CalZero:  return "cal zero";
    case ConsoleCmd::CalSet:   return "cal set";
    case ConsoleCmd::Ls:       return "ls";
    case ConsoleCmd::Dump:     return "dump";
    case ConsoleCmd::Version:  return "version";
  }
  return "?";
}

}  // namespace adis
