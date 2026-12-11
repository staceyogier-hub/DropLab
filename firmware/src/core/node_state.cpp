// ADIS ADR firmware — core/node_state.cpp
#include "core/node_state.h"

#include "config.h"

namespace adis {

NodeConfig NodeConfig::defaultConfig() {
  NodeConfig c;
  c.pretrigger_s = config::kPretriggerSeconds;
  c.post_trigger_s = config::kPostTriggerSeconds;
  c.g_threshold = config::kTrigGThresholdDefault;
  c.kn_threshold = config::kTrigKnThresholdDefault;
  c.debounce_ms = config::kTriggerDebounceMs;
  return c;
}

NodeController::NodeController(const NodeConfig& cfg) : cfg_(cfg) {
  TriggerConfig tc;
  tc.g_threshold = cfg_.g_threshold;
  tc.kn_threshold = cfg_.kn_threshold;
  tc.radio_enabled = true;
  tc.manual_enabled = true;
  tc.debounce_s = static_cast<double>(cfg_.debounce_ms) / 1000.0;
  trigger_.setConfig(tc);
}

void NodeController::setBatteryLow(bool low) {
  batt_low_ = low;
  // A low battery that appears mid-capture is handled by main.cpp calling
  // disarm() (which routes LOGGING -> POST so the file is closed cleanly). The
  // flag here keeps the node unarmable and lights the low-battery LED.
}

bool NodeController::armable(ArmRefusal& why) const {
  if (batt_low_) {
    why = ArmRefusal::LowBattery;
    return false;
  }
  if (!sensors_ok_) {
    why = ArmRefusal::SensorMissing;
    return false;
  }
  if (!card_ready_) {
    why = ArmRefusal::CardNotReady;
    return false;
  }
  why = ArmRefusal::None;
  return true;
}

NodeOutcome NodeController::enterArmed() {
  NodeOutcome out;
  trigger_.arm();
  open_index_ = next_index_++;
  have_trigger_t_ = false;
  state_ = NodeState::Armed;
  out.open_file = true;
  out.file_index = open_index_;
  out.persist_armed_changed = true;
  out.persist_armed_value = true;
  persisted_armed_ = true;
  return out;
}

NodeOutcome NodeController::configComplete(bool rearm_requested) {
  NodeOutcome out;
  if (state_ != NodeState::Config) return out;
  ArmRefusal why = ArmRefusal::None;
  if (rearm_requested && armable(why)) {
    return enterArmed();  // restart during a capture -> fresh file, re-armed
  }
  state_ = NodeState::Idle;
  if (rearm_requested) {
    // We were armed before the reset but cannot re-arm now (e.g. low battery or
    // the card is gone): clear the persisted flag so we do not loop on it.
    out.persist_armed_changed = true;
    out.persist_armed_value = false;
    persisted_armed_ = false;
    out.refusal = why;
  }
  return out;
}

NodeOutcome NodeController::arm() {
  NodeOutcome out;
  if (state_ != NodeState::Idle) {
    out.refusal = ArmRefusal::NotIdle;
    return out;
  }
  ArmRefusal why = ArmRefusal::None;
  if (!armable(why)) {
    out.refusal = why;
    return out;
  }
  return enterArmed();
}

NodeOutcome NodeController::disarm() {
  NodeOutcome out;
  switch (state_) {
    case NodeState::Armed:
      // No trigger yet: close the (header-only) file and stand down.
      trigger_.disarm();
      state_ = NodeState::Idle;
      out.close_file = true;
      out.persist_armed_changed = true;
      out.persist_armed_value = false;
      persisted_armed_ = false;
      break;
    case NodeState::Logging:
      // Stop an in-progress capture cleanly: drain the tail in POST, then close.
      state_ = NodeState::Post;
      break;
    default:
      break;  // Idle/Config/Post/Offload: nothing to do
  }
  return out;
}

NodeOutcome NodeController::fireTrigger(const TriggerEvent& ev) {
  NodeOutcome out;
  state_ = NodeState::Logging;
  trigger_t_s_ = ev.t_s;
  have_trigger_t_ = true;
  out.flush_pretrigger = true;
  out.write_trigger = true;
  out.trigger = ev;
  return out;
}

NodeOutcome NodeController::onSample(double t_s, float resultant_g, bool have_g,
                                     float max_kN, bool have_kN) {
  NodeOutcome out;
  if (state_ != NodeState::Armed) return out;
  TriggerEvent ev;
  if (have_g && trigger_.onResultantG(t_s, resultant_g, ev)) return fireTrigger(ev);
  if (have_kN && trigger_.onTensionKn(t_s, max_kN, ev)) return fireTrigger(ev);
  return out;
}

NodeOutcome NodeController::onRadioTrigger(double t_s) {
  NodeOutcome out;
  if (state_ != NodeState::Armed) return out;  // must be armed first
  TriggerEvent ev;
  if (trigger_.onRadio(t_s, ev)) return fireTrigger(ev);
  return out;
}

NodeOutcome NodeController::onManualMark(double t_s) {
  NodeOutcome out;
  if (state_ == NodeState::Armed) {
    TriggerEvent ev;
    if (trigger_.onManual(t_s, ev)) return fireTrigger(ev);
    return out;
  }
  if (state_ == NodeState::Logging) {
    // A mark during a capture: annotate the stream with a manual trigger record
    // without changing state (the capture is already running).
    out.write_trigger = true;
    out.trigger.source = TriggerSource::Manual;
    out.trigger.t_s = t_s;
    out.trigger.value = 0.0f;
    return out;
  }
  return out;  // ignored otherwise
}

NodeOutcome NodeController::onTime(double now_s) {
  NodeOutcome out;
  if (state_ == NodeState::Logging && have_trigger_t_ &&
      (now_s - trigger_t_s_) >= static_cast<double>(cfg_.post_trigger_s)) {
    state_ = NodeState::Post;  // main.cpp drains the tail, then calls postDrained()
  }
  return out;
}

NodeOutcome NodeController::postDrained() {
  NodeOutcome out;
  if (state_ != NodeState::Post) return out;
  trigger_.disarm();
  have_trigger_t_ = false;
  state_ = NodeState::Idle;
  out.close_file = true;
  out.persist_armed_changed = true;
  out.persist_armed_value = false;
  persisted_armed_ = false;
  return out;
}

NodeOutcome NodeController::offloadStart() {
  NodeOutcome out;
  if (state_ == NodeState::Idle) {
    state_ = NodeState::Offload;
  } else {
    out.refusal = ArmRefusal::NotIdle;
  }
  return out;
}

NodeOutcome NodeController::offloadDone() {
  NodeOutcome out;
  if (state_ == NodeState::Offload) state_ = NodeState::Idle;
  return out;
}

LedPattern NodeController::led() const {
  if (fault_) return LedPattern::Fault;
  if (batt_low_) return LedPattern::LowBattery;
  switch (state_) {
    case NodeState::Armed:
      return LedPattern::Armed;
    case NodeState::Logging:
    case NodeState::Post:
      return LedPattern::Logging;
    case NodeState::Config:
    case NodeState::Idle:
    case NodeState::Offload:
    default:
      return time_locked_ ? LedPattern::TimeLocked : LedPattern::Idle;
  }
}

const char* NodeController::stateName(NodeState s) {
  switch (s) {
    case NodeState::Config:  return "CONFIG";
    case NodeState::Idle:    return "IDLE";
    case NodeState::Armed:   return "ARMED";
    case NodeState::Logging: return "LOGGING";
    case NodeState::Post:    return "POST";
    case NodeState::Offload: return "OFFLOAD";
  }
  return "?";
}

const char* NodeController::ledName(LedPattern p) {
  switch (p) {
    case LedPattern::Idle:       return "idle";
    case LedPattern::TimeLocked: return "time-locked";
    case LedPattern::Armed:      return "armed";
    case LedPattern::Logging:    return "logging";
    case LedPattern::Fault:      return "fault";
    case LedPattern::LowBattery: return "low-battery";
  }
  return "?";
}

const char* NodeController::refusalName(ArmRefusal r) {
  switch (r) {
    case ArmRefusal::None:          return "ok";
    case ArmRefusal::NotIdle:       return "not idle";
    case ArmRefusal::SensorMissing: return "required sensor missing";
    case ArmRefusal::CardNotReady:  return "SD card not ready";
    case ArmRefusal::LowBattery:    return "battery low";
  }
  return "?";
}

}  // namespace adis
