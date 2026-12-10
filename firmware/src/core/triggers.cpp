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
  if (resultant_g < cfg_.g_threshold) {
    g_run_ = 0;  // crossing must be CONSECUTIVE (debounce)
    return false;
  }
  const std::uint16_t need = cfg_.debounce_samples ? cfg_.debounce_samples : 1;
  if (++g_run_ < need) return false;
  return fire(TriggerSource::GThreshold, t_s, resultant_g, ev);
}

bool TriggerEngine::onTensionKn(double t_s, float kN, TriggerEvent& ev) {
  if (!armed_ || fired_) return false;
  if (cfg_.kn_threshold <= 0.0f) return false;
  if (kN < cfg_.kn_threshold) {
    kn_run_ = 0;  // debounce: reset the run on any sub-threshold sample
    return false;
  }
  const std::uint16_t need = cfg_.debounce_samples ? cfg_.debounce_samples : 1;
  if (++kn_run_ < need) return false;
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
