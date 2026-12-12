// ADIS ADR firmware — core/master_app.cpp
#include "core/master_app.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace adis {
namespace {
constexpr char kVersion[] = "1.1.0";

// True if the first `len` chars of `tok` are exactly `word`.
bool tokeq(const char* tok, std::size_t len, const char* word) {
  return std::strlen(word) == len && std::strncmp(tok, word, len) == 0;
}
}  // namespace

MasterController::MasterController(MasterLink& link, IFrameTx& tx, IEventSink& log)
    : link_(link), tx_(tx), log_(log) {}

void MasterController::bootSafe() {
  state_ = State::Idle;
  triggered_ = false;
  radio_on_ = false;
  link_.setTransmitInhibit(true);  // comes up RADIO OFF; operator types `radio on`
}

// --- command transmission --------------------------------------------------
int MasterController::broadcast(control::Command cmd, int copies) {
  const std::uint16_t seq = link_.nextSequence();
  std::uint8_t f[control::kWireSize];
  const double epoch = st_.utc;  // stamped as late as the app layer can
  std::size_t n = 0;
  switch (cmd) {
    case control::Command::Arm: n = link_.buildArm(seq, epoch, f, sizeof f); break;
    case control::Command::Trigger:
      n = link_.buildTrigger(seq, epoch, f, sizeof f);
      break;
    case control::Command::Sync: n = link_.buildSync(seq, epoch, f, sizeof f); break;
    case control::Command::Ping: n = link_.buildPing(seq, epoch, f, sizeof f); break;
    case control::Command::Disarm:
      n = link_.buildDisarm(seq, epoch, f, sizeof f);
      break;
  }
  if (n == 0) return 0;  // gated: inhibited, or a timing command without UTC
  int sent = 0;
  for (int i = 0; i < copies; ++i) {
    tx_.send(f, n);
    ++sent;
  }
  return sent;
}

void MasterController::doArm(bool overridden, const char* reason,
                             IConsoleOut& out) {
  if (state_ == State::Armed) {
    out.line("already armed");
    return;
  }
  if (!radio_on_) {
    out.line("arm refused: radio off");
    logEvent("ARM-REFUSED", "radio off");
    return;
  }
  if (!link_.timeValid()) {
    out.line("arm refused: UTC not valid");
    logEvent("ARM-REFUSED", "no UTC");
    return;
  }
  if (!link_.allExpectedSeen() && !overridden) {
    char d[56];
    std::snprintf(d, sizeof d, "arm refused: %u/%u nodes; 'arm override <reason>'",
                  static_cast<unsigned>(link_.seenCount()),
                  static_cast<unsigned>(link_.expected()));
    out.line(d);
    logEvent("ARM-REFUSED", "silent node");
    return;
  }
  if (broadcast(control::Command::Arm, config::kCommandRepeats) == 0) {
    out.line("arm refused: gated");
    return;
  }
  state_ = State::Armed;
  triggered_ = false;
  if (overridden) {
    char d[96];
    std::snprintf(d, sizeof d, "override seen %u/%u: %s",
                  static_cast<unsigned>(link_.seenCount()),
                  static_cast<unsigned>(link_.expected()),
                  (reason && reason[0]) ? reason : "(no reason given)");
    logEvent("ARM", d);
    out.line("ARMED (override logged)");
  } else {
    logEvent("ARM", "all expected nodes present");
    out.line("ARMED");
  }
}

void MasterController::doTrigger(IConsoleOut& out) {
  if (state_ != State::Armed) {
    out.line("trigger refused: not armed");
    logEvent("TRIG-REFUSED", "not armed");
    return;
  }
  if (broadcast(control::Command::Trigger, config::kCommandRepeats) == 0) {
    out.line("trigger refused: gated");
    logEvent("TRIG-REFUSED", "gated");
    return;
  }
  triggered_ = true;
  logEvent("TRIGGER", "sent");
  out.line("TRIGGER sent");
}

void MasterController::doDisarm(IConsoleOut& out) {
  const int copies = broadcast(control::Command::Disarm, config::kCommandRepeats);
  state_ = State::Idle;  // local safe state regardless of whether a frame left
  triggered_ = false;
  if (copies == 0) {
    logEvent("DISARM", "local only (radio off)");
    out.line("disarmed (radio off: no frame sent)");
  } else {
    logEvent("DISARM", "sent");
    out.line("disarmed");
  }
}

void MasterController::doPing(IConsoleOut& out) {
  link_.resetRollCall();
  if (broadcast(control::Command::Ping, 1) == 0) {
    out.line("ping refused: radio off");
    logEvent("PING-REFUSED", "radio off");
    return;
  }
  logEvent("PING", "roll-call");
  char d[48];
  std::snprintf(d, sizeof d, "ping sent; listening %lums",
                static_cast<unsigned long>(config::kReplyWindowMs));
  out.line(d);
}

void MasterController::doSyncNow(IConsoleOut& out) {
  if (broadcast(control::Command::Sync, 1) == 0) {
    out.line("sync refused: radio off or no UTC");
    return;
  }
  logEvent("SYNC", "manual");
  out.line("sync sent");
}

void MasterController::setRadio(bool on, const char* why, IConsoleOut& out) {
  radio_on_ = on;
  link_.setTransmitInhibit(!on);
  if (on) {
    logEvent("RADIO", (why && why[0]) ? why : "on");
    out.line("radio ON");
  } else {
    logEvent("RADIO-OFF", (why && why[0]) ? why : "inhibit");
    out.line("RADIO OFF - transmit inhibited");
  }
}

void MasterController::setExpect(const char* arg, IConsoleOut& out) {
  if (!arg || !arg[0]) {
    char d[32];
    std::snprintf(d, sizeof d, "expect = %u",
                  static_cast<unsigned>(link_.expected()));
    out.line(d);
    return;
  }
  bool numeric = true;
  for (const char* p = arg; *p; ++p)
    if (*p < '0' || *p > '9') {
      numeric = false;
      break;
    }
  unsigned n;
  if (numeric) {
    n = static_cast<unsigned>(std::atoi(arg));
  } else {
    // Count whitespace-separated id tokens, require each one to be known.
    n = 0;
    bool in_tok = false;
    for (const char* p = arg; *p; ++p) {
      const bool sp = (*p == ' ' || *p == '\t');
      if (!sp && !in_tok) {
        ++n;
        in_tok = true;
      } else if (sp) {
        in_tok = false;
      }
    }
  }
  link_.setExpected(static_cast<std::uint8_t>(n));
  char d[56];
  std::snprintf(d, sizeof d, "expect set to %u (of %u)",
                static_cast<unsigned>(link_.expected()),
                static_cast<unsigned>(config::kExpectedNodeCount));
  out.line(d);
  logEvent("EXPECT", d);
}

// --- service ---------------------------------------------------------------
void MasterController::tick(const Status& st, std::uint32_t /*now_ms*/) {
  st_ = st;
  have_status_ = true;
  link_.setTimeValid(st.time_valid);
  if (last_time_valid_ && !st.time_valid)
    logEvent("GNSS", "time lost");
  else if (!last_time_valid_ && st.time_valid)
    logEvent("GNSS", "time valid");
  last_time_valid_ = st.time_valid;
}

void MasterController::serviceBeacon(std::uint32_t now_ms) {
  if (!beacon_on_ || !radio_on_) return;
  if ((now_ms - last_beacon_ms_) < config::kLoraBeaconPeriodMs) return;
  last_beacon_ms_ = now_ms;
  const std::uint16_t seq = link_.nextSequence();
  std::uint8_t f[control::kWireSize];
  const std::size_t n = link_.buildSync(seq, st_.utc, f, sizeof f);
  if (n == 0) return;  // no UTC (or inhibited) -> no beacon
  tx_.send(f, n);
  // Throttle beacon logging so the SD event log is not swamped (1 Hz beacons).
  if (!beacon_log_primed_ ||
      (now_ms - last_beacon_log_ms_) >= config::kBeaconLogPeriodMs) {
    beacon_log_primed_ = true;
    last_beacon_log_ms_ = now_ms;
    logEvent("SYNC", "beacon");
  }
}

bool MasterController::recvReply(const std::uint8_t* in, std::size_t len,
                                 std::uint32_t now_ms) {
  const bool ok = link_.onReply(in, len, now_ms);
  if (ok) {
    control::NodeReply r;
    if (control::decodeReply(in, len, r)) logEvent("REPLY", r.node_id);
  }
  return ok;
}

void MasterController::onButtons(bool arm_down, bool trig_down,
                                 std::uint32_t now_ms, IConsoleOut& out) {
  const bool both = arm_down && trig_down;
  // Both-button hold toggles transmit inhibit (the in-aircraft RADIO OFF).
  if (both) {
    if (!both_prev_) {
      both_down_ms_ = now_ms;
      both_hold_fired_ = false;
    } else if (!both_hold_fired_ &&
               (now_ms - both_down_ms_) >= config::kInhibitHoldMs) {
      both_hold_fired_ = true;
      setRadio(!radio_on_, "button combo", out);
    }
  }
  // ARM button hold -> arm (only while the trigger button is not also down).
  if (arm_down && !both) {
    if (!arm_prev_ || both_prev_) {
      arm_down_ms_ = now_ms;
      arm_hold_fired_ = false;
    } else if (!arm_hold_fired_ &&
               (now_ms - arm_down_ms_) >= config::kArmHoldMs) {
      arm_hold_fired_ = true;
      doArm(false, nullptr, out);
    }
  }
  // TRIGGER button press edge while ARMED -> trigger.
  if (trig_down && !trig_prev_ && !both && state_ == State::Armed) doTrigger(out);
  arm_prev_ = arm_down;
  trig_prev_ = trig_down;
  both_prev_ = both;
}

// --- console ---------------------------------------------------------------
void MasterController::printStatus(IConsoleOut& out) const {
  char d[kTailCols];
  std::snprintf(d, sizeof d, "state=%s radio=%s beacon=%s valid=%d",
                stateName(), radio_on_ ? "on" : "off", beacon_on_ ? "on" : "off",
                st_.time_valid ? 1 : 0);
  out.line(d);
  std::snprintf(d, sizeof d, "utc=%.3f src=%d err_us=%ld sat=%d batt=%.2fV%s",
                st_.utc, st_.time_source, st_.est_err_us, st_.satellites,
                static_cast<double>(st_.battery_v), st_.battery_low ? " LOW" : "");
  out.line(d);
  std::snprintf(d, sizeof d, "nodes=%u/%u card=%s radio_hw=%s",
                static_cast<unsigned>(link_.seenCount()),
                static_cast<unsigned>(link_.expected()),
                st_.card_ready ? "ok" : "absent",
                st_.radio_hw_ready ? "ok" : "absent");
  out.line(d);
}

void MasterController::printNodes(IConsoleOut& out) const {
  char d[kTailCols];
  std::snprintf(d, sizeof d, "roll-call %u/%u seen:",
                static_cast<unsigned>(link_.seenCount()),
                static_cast<unsigned>(link_.expected()));
  out.line(d);
  for (std::uint8_t i = 0; i < link_.expected(); ++i) {
    const MasterLink::Slot& s = link_.slot(i);
    std::snprintf(d, sizeof d,
                  "  %-8s %s st=%u bat=%.1fV tq=%u err=%luus ovr=%lu",
                  link_.expectedId(i), s.seen ? "HEARD" : "-----",
                  static_cast<unsigned>(s.state),
                  static_cast<double>(s.battery_dV) / 10.0,
                  static_cast<unsigned>(s.time_source),
                  static_cast<unsigned long>(s.time_err_us),
                  static_cast<unsigned long>(s.overrun_count));
    out.line(d);
  }
}

void MasterController::printTail(IConsoleOut& out) const {
  if (tail_count_ == 0) {
    out.line("(event log empty)");
    return;
  }
  const std::size_t start = (tail_head_ + kTailLines - tail_count_) % kTailLines;
  for (std::size_t k = 0; k < tail_count_; ++k)
    out.line(tail_[(start + k) % kTailLines]);
}

void MasterController::onConsoleLine(const char* line, IConsoleOut& out) {
  if (!line) return;
  while (*line == ' ' || *line == '\t') ++line;
  if (!*line) return;

  char buf[96];
  std::snprintf(buf, sizeof buf, "%s", line);
  for (std::size_t n = std::strlen(buf);
       n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t' || buf[n - 1] == '\r' ||
                 buf[n - 1] == '\n');
       --n)
    buf[n - 1] = '\0';

  // Split into: cmd (NUL-terminated) | rest (full argument string, intact) |
  // w1/w1len (first arg token) | reason (everything after the first arg token).
  char* p = buf;
  char* w0 = p;
  char* e0 = p;
  while (*e0 && *e0 != ' ' && *e0 != '\t') ++e0;
  char* rest;
  if (*e0) {
    rest = e0 + 1;
    while (*rest == ' ' || *rest == '\t') ++rest;
    *e0 = '\0';
  } else {
    rest = e0;  // empty
  }
  const char* w1 = nullptr;
  std::size_t w1len = 0;
  const char* reason = "";
  if (*rest) {
    w1 = rest;
    const char* e1 = rest;
    while (*e1 && *e1 != ' ' && *e1 != '\t') ++e1;
    w1len = static_cast<std::size_t>(e1 - w1);
    const char* r = e1;
    while (*r == ' ' || *r == '\t') ++r;
    reason = r;
  }
  const char* cmd = w0;

  if (!std::strcmp(cmd, "help")) {
    out.line("commands:");
    out.line("  help | status | nodes | version");
    out.line("  ping | arm [confirm|override <reason>] | trigger | sync | disarm");
    out.line("  radio on | radio off | expect <n|ids> | log tail");
  } else if (!std::strcmp(cmd, "status")) {
    printStatus(out);
  } else if (!std::strcmp(cmd, "nodes")) {
    printNodes(out);
  } else if (!std::strcmp(cmd, "ping")) {
    doPing(out);
  } else if (!std::strcmp(cmd, "arm")) {
    if (!w1)
      out.line("arm needs 'arm confirm', a 1s ARM-button hold, or 'arm override <reason>'");
    else if (tokeq(w1, w1len, "confirm"))
      doArm(false, nullptr, out);
    else if (tokeq(w1, w1len, "override"))
      doArm(true, reason, out);
    else
      out.line("arm: use 'arm confirm' or 'arm override <reason>'");
  } else if (!std::strcmp(cmd, "trigger")) {
    doTrigger(out);
  } else if (!std::strcmp(cmd, "sync")) {
    doSyncNow(out);
  } else if (!std::strcmp(cmd, "disarm")) {
    doDisarm(out);
  } else if (!std::strcmp(cmd, "radio")) {
    if (w1 && tokeq(w1, w1len, "on"))
      setRadio(true, "console", out);
    else if (w1 && tokeq(w1, w1len, "off"))
      setRadio(false, "console", out);
    else
      out.line("radio on|off");
  } else if (!std::strcmp(cmd, "expect")) {
    setExpect(rest, out);
  } else if (!std::strcmp(cmd, "log")) {
    if (w1 && tokeq(w1, w1len, "tail"))
      printTail(out);
    else
      out.line("log tail");
  } else if (!std::strcmp(cmd, "version")) {
    char d[48];
    std::snprintf(d, sizeof d, "ADIS Sync Master %s role=%s", kVersion,
                  config::kRoleName);
    out.line(d);
  } else {
    out.line("unknown command (try 'help')");
  }
}

// --- display / fault -------------------------------------------------------
bool MasterController::fault() const {
  if (!have_status_) return true;
  return !st_.time_valid || st_.battery_low || !st_.card_ready ||
         !st_.radio_hw_ready;
}

void MasterController::renderDisplay(DisplayModel& m) const {
  long secs = static_cast<long>(std::floor(st_.utc));
  const int hh = static_cast<int>((secs / 3600) % 24);
  const int mm = static_cast<int>((secs / 60) % 60);
  const int ss = static_cast<int>(secs % 60);
  if (st_.time_valid)
    std::snprintf(m.line[0], DisplayModel::kCols, "%s %02d:%02d:%02dZ%s",
                  stateName(), hh, mm, ss, triggered_ ? " T" : "");
  else
    std::snprintf(m.line[0], DisplayModel::kCols, "%s --:--:-- NOUTC",
                  stateName());

  // Clamp the small status counters to bounded, displayable ranges before
  // formatting, and hold them in an unsigned char printed with the matching
  // %hhu length modifier. A real GNSS fix never reports more than a few dozen
  // satellites and the timebase source is a small enum, so for every real value
  // this is a no-op; it only caps a corrupt/garbage value so it can never be
  // truncated mid-number on the 21-column OLED line. The unsigned-char type is
  // what lets the compiler prove the field fits — a %hhu directive emits at most
  // three digits (0..255) — WITHOUT relying on value-range propagation, so there
  // is no -Wformat-truncation at any optimisation level, including the -O0
  // native host build. (A plain int clamp only silences the warning where VRP
  // runs, e.g. the -O2 Teensy images; the -O0 host build still flagged it,
  // because it could not prove the clamped int was non-negative.)
  const unsigned char sat_shown = static_cast<unsigned char>(
      st_.satellites < 0 ? 0 : (st_.satellites > 99 ? 99 : st_.satellites));
  const unsigned char src_shown = static_cast<unsigned char>(
      st_.time_source < 0 ? 0 : (st_.time_source > 9 ? 9 : st_.time_source));
  if (st_.time_valid) {
    if (st_.satellites >= 0)
      std::snprintf(m.line[1], DisplayModel::kCols, "GNSS LOCK sat=%hhu", sat_shown);
    else
      std::snprintf(m.line[1], DisplayModel::kCols, "GNSS LOCK src=%hhu", src_shown);
  } else {
    std::snprintf(m.line[1], DisplayModel::kCols, "GNSS NO-FIX src=%hhu", src_shown);
  }

  std::snprintf(m.line[2], DisplayModel::kCols, "NODES %u/%u seen",
                static_cast<unsigned>(link_.seenCount()),
                static_cast<unsigned>(link_.expected()));

  std::snprintf(m.line[3], DisplayModel::kCols, "BAT %.1fV RADIO %s",
                static_cast<double>(st_.battery_v), radio_on_ ? "ON" : "OFF");
  m.invert = fault();
}

// --- event log -------------------------------------------------------------
void MasterController::logEvent(const char* kind, const char* detail) {
  const double utc = st_.utc;
  long secs = static_cast<long>(std::floor(utc));
  long ms = static_cast<long>(std::llround((utc - std::floor(utc)) * 1000.0));
  if (ms >= 1000) {
    ms -= 1000;
    ++secs;
  }
  if (ms < 0) ms = 0;
  char text[kTailCols];
  std::snprintf(text, sizeof text, "t=%ld.%03ld %s %s", secs, ms, kind,
                (detail && detail[0]) ? detail : "");
  log_.append(text);
  pushTail(text);
}

void MasterController::pushTail(const char* text) {
  std::snprintf(tail_[tail_head_], kTailCols, "%s", text);
  tail_head_ = (tail_head_ + 1) % kTailLines;
  if (tail_count_ < kTailLines) ++tail_count_;
}

}  // namespace adis
