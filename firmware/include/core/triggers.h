// ADIS ADR firmware — core/triggers.h
//
// Trigger detection (Rule 7). The node continuously samples into a ring buffer
// holding at least PRETRIGGER_S of history. When a trigger fires, the logger
// flushes the pre-trigger history and keeps logging for the post-trigger
// window. Each trigger records its SOURCE and the time it fired.
//
// Sources: g-threshold, kN-threshold, radio control packet, manual mark.
// Pure: fed values and times, reports trigger events. Thresholds are passed in
// (from config.h / the SD calibration file), never hard-coded here.

#pragma once

#include <cstdint>

namespace adis {

enum class TriggerSource : std::uint8_t {
  None = 0,
  GThreshold = 1,
  KnThreshold = 2,
  Radio = 3,
  Manual = 4,
};

struct TriggerEvent {
  TriggerSource source = TriggerSource::None;
  double t_s = 0.0;    // UTC seconds when the trigger fired
  float value = 0.0f;  // crossing value (g or kN); 0 for radio/manual
};

struct TriggerConfig {
  float g_threshold = 0.0f;    // resultant g to fire GThreshold (<=0 disables)
  float kn_threshold = 0.0f;   // tension kN to fire KnThreshold (<=0 disables)
  bool radio_enabled = true;   // accept radio trigger packets
  bool manual_enabled = true;  // accept manual marks
};

// Single-shot per arm: once a trigger fires, further crossings are ignored
// until re-armed.
class TriggerEngine {
 public:
  explicit TriggerEngine(const TriggerConfig& cfg = TriggerConfig{})
      : cfg_(cfg) {}

  void setConfig(const TriggerConfig& cfg) { cfg_ = cfg; }
  const TriggerConfig& config() const { return cfg_; }

  void arm() {
    armed_ = true;
    fired_ = false;
    last_ = TriggerEvent{};
  }
  void disarm() { armed_ = false; }
  bool armed() const { return armed_; }
  bool fired() const { return fired_; }
  const TriggerEvent& last() const { return last_; }

  bool onResultantG(double t_s, float resultant_g, TriggerEvent& ev);
  bool onTensionKn(double t_s, float kN, TriggerEvent& ev);
  bool onRadio(double t_s, TriggerEvent& ev);
  bool onManual(double t_s, TriggerEvent& ev);

 private:
  bool fire(TriggerSource src, double t_s, float value, TriggerEvent& ev);

  TriggerConfig cfg_;
  bool armed_ = false;
  bool fired_ = false;
  TriggerEvent last_{};
};

}  // namespace adis
