// ADIS ADR firmware — core/node_state.h
//
// The node capture state machine and its trigger integration (Rules 7 and the
// run-time control flow). It owns NO hardware: it is a pure, framework-free
// decision engine that main.cpp drives with events (arm/disarm, drained-sample
// statistics, radio/manual triggers, battery/sensor/card conditions, time) and
// that returns a NodeOutcome describing the side effects main.cpp must perform
// on the Sampler / LogWriter / SD (open a file, flush the pre-trigger history,
// write a trigger record, close the file, persist the "were we armed?" flag).
// Keeping it pure lets every transition be host-unit-tested in the native env
// (Rule 9).
//
// Lifecycle:
//   CONFIG  -> probing sensors / loading calibration at boot.
//   IDLE    -> ready; not armed.
//   ARMED   -> log file open + pre-allocated, pre-trigger history rolling,
//              waiting for a trigger (Rule 7).
//   LOGGING -> a trigger fired: the history was flushed, live samples stream.
//   POST    -> the post-trigger window elapsed (or a stop): drain the tail and
//              close the file.
//   OFFLOAD -> serving logged files over the console; sampling paused.
//
// Re-arm after a (watchdog) restart: if the persisted "were we armed" flag
// survives a reset, the node returns straight to ARMED on a FRESH file index, so
// a restart during a capture yields a second, non-overlapping file rather than
// overwriting the first (Rule 4 / power-loss safety).

#pragma once

#include <cstdint>

#include "core/triggers.h"

namespace adis {

enum class NodeState : std::uint8_t {
  Config = 0,
  Idle = 1,
  Armed = 2,
  Logging = 3,
  Post = 4,
  Offload = 5,
};

// Status LED patterns (documented in docs/led-patterns.md). The six here are the
// operator-facing states; CONFIG shows Idle and POST shows Logging.
enum class LedPattern : std::uint8_t {
  Idle = 0,        // slow blink  — powered, not time-locked, not armed
  TimeLocked = 1,  // double blink — idle and the timebase is GNSS/beacon locked
  Armed = 2,       // steady on   — armed, waiting for a trigger
  Logging = 3,     // fast blink  — a capture is being written
  Fault = 4,       // rapid stutter — a required sensor / the card failed
  LowBattery = 5,  // brief on, long off — battery below the stop threshold
};

// Why an arm request was refused (surfaced to the console and the radio ping).
enum class ArmRefusal : std::uint8_t {
  None = 0,
  NotIdle = 1,        // not in a state from which arming is allowed
  SensorMissing = 2,  // a sensor the role requires is absent/unhealthy
  CardNotReady = 3,   // no usable SD card / the log file could not be opened
  LowBattery = 4,     // battery below the stop threshold
};

// Side effects the controller asks main.cpp to perform. The controller never
// touches hardware itself; main.cpp applies these against the Sampler/LogWriter.
struct NodeOutcome {
  bool open_file = false;         // open + pre-allocate + write header (fresh index)
  std::uint32_t file_index = 0;   // which capture index to open (when open_file)
  bool flush_pretrigger = false;  // write the pre-trigger history, oldest first
  bool write_trigger = false;     // write `trigger` as a trigger record
  bool close_file = false;        // write footer + close the file
  bool persist_armed_changed = false;  // the EEPROM re-arm flag should be updated
  bool persist_armed_value = false;    //   ... to this value
  TriggerEvent trigger{};              // valid when write_trigger
  ArmRefusal refusal = ArmRefusal::None;  // set when an arm request was refused
};

struct NodeConfig {
  float pretrigger_s = 3.0f;
  float post_trigger_s = 12.0f;
  float g_threshold = 2.5f;
  float kn_threshold = 5.0f;
  std::uint16_t debounce_ms = 50;  // time-based trigger debounce (reference)
  // Default configuration drawn from config.h (role thresholds / windows).
  static NodeConfig defaultConfig();
};

class NodeController {
 public:
  explicit NodeController(const NodeConfig& cfg = NodeConfig::defaultConfig());

  // --- environment conditions (main.cpp pushes these as it learns them) ---
  void setSensorsHealthy(bool ok) { sensors_ok_ = ok; }
  void setCardReady(bool ok) { card_ready_ = ok; }
  void setBatteryLow(bool low);  // low battery stops an in-progress capture
  void setTimeLocked(bool locked) { time_locked_ = locked; }
  void setFault(bool fault) { fault_ = fault; }

  // Seed the next fresh-file index from persisted storage (EEPROM) at boot so a
  // restart does not reuse a previous file's index. Call before configComplete.
  void seedFileIndex(std::uint32_t next_index) { next_index_ = next_index; }

  // --- lifecycle events (each returns the side effects to apply) ---
  // Leave CONFIG. rearm_requested = the persisted "we were armed" flag survived
  // a reset; if armable we go straight back to ARMED on a fresh file.
  NodeOutcome configComplete(bool rearm_requested);

  NodeOutcome arm();     // console / radio arm
  NodeOutcome disarm();  // console / radio disarm or stop

  // One drained sample's trigger-relevant scalars at UTC `t_s`: `resultant_g`
  // from the high-g accel (or IMU), `max_kN` the largest active load channel.
  // Acted on only in ARMED; fires at most one trigger per arm (single-shot).
  NodeOutcome onSample(double t_s, float resultant_g, bool have_g, float max_kN,
                       bool have_kN);

  NodeOutcome onRadioTrigger(double t_s);  // radio trigger packet (Rule 7)
  NodeOutcome onManualMark(double t_s);    // console 'mark'

  // Advance the post-trigger timer with the latest sample/UTC time. In LOGGING,
  // once post_trigger_s has elapsed since the trigger, moves to POST.
  NodeOutcome onTime(double now_s);

  // POST has drained the tail (main.cpp streamed the remaining ring): close the
  // file and return to IDLE.
  NodeOutcome postDrained();

  NodeOutcome offloadStart();  // console 'dump'/offload: pause, serve files
  NodeOutcome offloadDone();

  // --- queries ---
  NodeState state() const { return state_; }
  LedPattern led() const;
  bool armed() const { return state_ == NodeState::Armed || capturing(); }
  bool capturing() const {
    return state_ == NodeState::Logging || state_ == NodeState::Post;
  }
  std::uint32_t currentFileIndex() const { return open_index_; }
  std::uint32_t nextFileIndex() const { return next_index_; }
  const TriggerEngine& trigger() const { return trigger_; }

  static const char* stateName(NodeState s);
  const char* stateName() const { return stateName(state_); }
  static const char* ledName(LedPattern p);
  static const char* refusalName(ArmRefusal r);

 private:
  bool armable(ArmRefusal& why) const;
  NodeOutcome enterArmed();          // open a fresh file + arm the trigger engine
  NodeOutcome fireTrigger(const TriggerEvent& ev);  // ARMED -> LOGGING

  NodeConfig cfg_;
  TriggerEngine trigger_;
  NodeState state_ = NodeState::Config;

  std::uint32_t next_index_ = 0;   // next fresh file index to hand out
  std::uint32_t open_index_ = 0;   // index of the file currently/last opened
  double trigger_t_s_ = 0.0;       // UTC of the trigger (post-window base)
  bool have_trigger_t_ = false;

  bool sensors_ok_ = false;
  bool card_ready_ = false;
  bool batt_low_ = false;
  bool time_locked_ = false;
  bool fault_ = false;
  bool persisted_armed_ = false;   // mirror of the EEPROM re-arm flag
};

}  // namespace adis
