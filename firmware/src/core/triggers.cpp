// ADIS ADR firmware — core/triggers.cpp
#include "core/triggers.h"

namespace adis {

bool TriggerEngine::fire(TriggerSource src, double t_s, float value,
                         TriggerEvent& ev) {
  ev.source = src;
  ev.t_s = t_s;
  ev.value = value;
  last_ = ev;
  fired_ = true;
  return true;
}

bool TriggerEngine::onResultantG(double t_s, float resultant_g,
                                 TriggerEvent& ev) {
  if (!armed_ || fired_) return false;
  if (cfg_.g_threshold <= 0.0f) return false;
  if (resultant_g < cfg_.g_threshold) return false;  // below threshold
  // Time-based debounce lockout (reference scheme): suppress a crossing that
  // falls within `debounce_s` of the previous one. Seeded far in the past by
  // arm(), so the first crossing fires immediately.
  if (t_s - last_cross_t_s_ <= cfg_.debounce_s) return false;
  last_cross_t_s_ = t_s;
  return fire(TriggerSource::GThreshold, t_s, resultant_g, ev);
}

bool TriggerEngine::onTensionKn(double t_s, float kN, TriggerEvent& ev) {
  if (!armed_ || fired_) return false;
  if (cfg_.kn_threshold <= 0.0f) return false;
  if (kN < cfg_.kn_threshold) return false;  // below threshold
  if (t_s - last_cross_t_s_ <= cfg_.debounce_s) return false;  // lockout
  last_cross_t_s_ = t_s;
  return fire(TriggerSource::KnThreshold, t_s, kN, ev);
}

bool TriggerEngine::onRadio(double t_s, TriggerEvent& ev) {
  if (!armed_ || fired_) return false;
  if (!cfg_.radio_enabled) return false;
  return fire(TriggerSource::Radio, t_s, 0.0f, ev);
}

bool TriggerEngine::onManual(double t_s, TriggerEvent& ev) {
  if (!armed_ || fired_) return false;
  if (!cfg_.manual_enabled) return false;
  return fire(TriggerSource::Manual, t_s, 0.0f, ev);
}

}  // namespace adis
