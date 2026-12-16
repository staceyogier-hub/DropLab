// ADIS ADR firmware — core/master_app.h
//
// The Sync Master console application, framework-free so the whole of its
// behaviour is host-unit-tested (test/test_syncmaster). It owns:
//   * a small IDLE/ARMED state machine (control link only — Rule 1);
//   * arm/trigger SAFETY: arming needs the ARM button HELD (kArmHoldMs) or a
//     typed `arm confirm`; it is refused until UTC is valid and refused if any
//     expected node has not answered the last ping, unless overridden with a
//     logged reason; a trigger is accepted only while ARMED; ARM / TRIGGER /
//     DISARM are each transmitted kCommandRepeats times reusing ONE sequence so
//     a lost packet does not matter and the nodes drop the repeats;
//   * TRANSMIT INHIBIT (console `radio off` or a both-button hold) that stops
//     every transmission and shows RADIO OFF — for use in / near aircraft;
//   * a roll-call of the expected nodes (via MasterLink), listened for after a
//     PING in ID-derived slots;
//   * an EVENT LOG (every command sent, reply heard, state change and GNSS loss
//     with a UTC time) forwarded to the SD text log — trial evidence;
//   * a 4-line DISPLAY model that inverts on a fault.
//
// Hardware is injected as three tiny ports (IFrameTx / IEventSink / IConsoleOut),
// so nothing here depends on Arduino, the radio, the OLED or SD. The Teensy entry
// point (src/syncmaster.cpp) supplies the real implementations; the native test
// supplies fakes. The 1 Hz sync beacon is stamped with the master's current UTC
// (as late as the app layer can, immediately before the send); the node subtracts
// the fixed airtime (config::kBeaconRadioLatencyS) on receive.

#pragma once

#include <cstddef>
#include <cstdint>

#include "config.h"
#include "core/control_packet.h"
#include "core/radio_link.h"

namespace adis {

// 4-line text model for the SSD1306 128x64 OLED (~21 chars per line at 6x8) plus
// a fault-invert flag. Pure data so it is host-testable; the OLED driver renders it.
struct DisplayModel {
  static constexpr std::size_t kLines = 4;
  static constexpr std::size_t kCols = 22;  // 21 visible chars + NUL
  char line[kLines][kCols] = {{0}};
  bool invert = false;
};

// --- ports (dependency-injected; framework-free) ---
class IFrameTx {  // transmit one raw control frame over the radio
 public:
  virtual ~IFrameTx() = default;
  virtual void send(const std::uint8_t* buf, std::size_t len) = 0;
};
class IEventSink {  // append one formatted line to the SD event log
 public:
  virtual ~IEventSink() = default;
  virtual void append(const char* line) = 0;
};
class IConsoleOut {  // one line of console output
 public:
  virtual ~IConsoleOut() = default;
  virtual void line(const char* text) = 0;
};

class MasterController {
 public:
  enum class State : std::uint8_t { Idle = 0, Armed = 1 };

  // Status snapshot pushed each service tick (from the timebase / GNSS / battery).
  struct Status {
    double utc = 0.0;
    bool time_valid = false;
    int satellites = -1;    // -1 = unknown (GNSS driver not written yet)
    float battery_v = 0.0f;
    bool battery_low = false;
    bool card_ready = false;
    bool radio_hw_ready = false;
    int time_source = 0;    // Timebase::Source
    long est_err_us = 0;    // estimated timebase error, microseconds
  };

  MasterController(MasterLink& link, IFrameTx& tx, IEventSink& log);

  // --- service (call each main-loop iteration) ---
  void tick(const Status& st, std::uint32_t now_ms);
  void serviceBeacon(std::uint32_t now_ms);  // 1 Hz sync beacon while enabled
  void onButtons(bool arm_down, bool trig_down, std::uint32_t now_ms,
                 IConsoleOut& out);
  // Feed a received 0xAE reply into the roll-call and log it ("reply heard").
  // Returns true if it matched an expected node.
  bool recvReply(const std::uint8_t* in, std::size_t len, std::uint32_t now_ms);

  // --- console (full command set) ---
  void onConsoleLine(const char* line, IConsoleOut& out);

  // Boot into the safe state: IDLE with the radio inhibited (RADIO OFF). A
  // watchdog-rebooted master therefore never resumes transmitting on its own; the
  // operator re-enables with `radio on`.
  void bootSafe();

  // --- accessors for the LED / display / tests ---
  State state() const { return state_; }
  const char* stateName() const { return state_ == State::Armed ? "ARMED" : "IDLE"; }
  bool armed() const { return state_ == State::Armed; }
  bool radioOn() const { return radio_on_; }
  bool beaconOn() const { return beacon_on_; }
  bool triggered() const { return triggered_; }
  bool fault() const;
  void renderDisplay(DisplayModel& m) const;

 private:
  // Build a command ONCE (one sequence) and transmit `copies` identical frames.
  // Returns the number actually sent (0 if gated off: inhibited, or timing
  // command without UTC).
  int broadcast(control::Command cmd, int copies);
  void doArm(bool overridden, const char* reason, IConsoleOut& out);
  void doTrigger(IConsoleOut& out);
  void doDisarm(IConsoleOut& out);
  void doPing(IConsoleOut& out);
  void doSyncNow(IConsoleOut& out);
  void setRadio(bool on, const char* why, IConsoleOut& out);
  void setExpect(const char* arg, IConsoleOut& out);
  void printStatus(IConsoleOut& out) const;
  void printNodes(IConsoleOut& out) const;
  void printTail(IConsoleOut& out) const;

  void logEvent(const char* kind, const char* detail);
  void pushTail(const char* text);

  MasterLink& link_;
  IFrameTx& tx_;
  IEventSink& log_;

  State state_ = State::Idle;
  bool radio_on_ = true;   // bootSafe() sets this false on the real device
  bool triggered_ = false;
  bool beacon_on_ = true;

  Status st_{};
  bool have_status_ = false;
  bool last_time_valid_ = false;

  std::uint32_t last_beacon_ms_ = 0;
  std::uint32_t last_beacon_log_ms_ = 0;
  bool beacon_log_primed_ = false;

  // button edge / hold tracking
  bool arm_prev_ = false;
  bool trig_prev_ = false;
  bool both_prev_ = false;
  std::uint32_t arm_down_ms_ = 0;
  std::uint32_t both_down_ms_ = 0;
  bool arm_hold_fired_ = false;
  bool both_hold_fired_ = false;

  // event-log tail ring (for `log tail`)
  static constexpr std::size_t kTailLines = 16;
  static constexpr std::size_t kTailCols = 72;
  char tail_[kTailLines][kTailCols] = {{0}};
  std::size_t tail_head_ = 0;
  std::size_t tail_count_ = 0;
};

}  // namespace adis
