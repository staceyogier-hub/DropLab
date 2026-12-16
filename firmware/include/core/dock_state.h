// ADIS ADR firmware — core/dock_state.h
//
// Rev B carrier dock / charge interlock (12 Dec 2026). Two ACTIVE-LOW, open-drain
// sense lines with pull-ups (board_pins::kChargeStatus = pin 4, kDockDetect =
// pin 8):
//
//   * DOCK_DET (pin 8): LOW = dock / charge power present. A docked node is on or
//     near charge in the aircraft or handling area, so it MUST NOT arm and its
//     radio transmitter MUST be inhibited. HIGH = free (undocked).
//   * CHG_STAT (pin 4): BQ24074 charge status. Steady LOW = charging; HIGH = not
//     charging (done / no charge). A ~2 Hz FLASH (per the BQ24074 datasheet)
//     signals a charger safety-timer fault, surfaced as chargerTimerFault().
//
// Inputs are the RAW pin levels as read by digitalRead() with INPUT_PULLUP, so
// `level_high == true` means the pin reads HIGH (idle/inactive) and `false` means
// LOW (asserted). Keeping that convention explicit avoids an inverted-logic bug.
//
// Framework-free and host-tested (test/test_dock_state). The safety policy
// (mayArm / transmitInhibited) is the load-bearing part; the flash detector is a
// best-effort fault annunciator over a sliding window of CHG_STAT transitions.

#pragma once

#include <cstdint>

namespace adis {

class DockState {
 public:
  // Window and toggle count that mark CHG_STAT as "flashing" (charger-timer fault
  // per the BQ24074). ~2 Hz over ~2 s is >= 4 edges; require 4 to avoid a single
  // connect/disconnect bounce tripping it.
  static constexpr std::uint32_t kFlashWindowMs = 2000;
  static constexpr std::uint8_t kFlashEdges = 4;

  // DOCK_DET (pin 8). level_high == pin reads HIGH (undocked); LOW = docked.
  void updateDockDetect(bool level_high) { dock_asserted_ = !level_high; }

  // CHG_STAT (pin 4) at time t_ms. level_high == HIGH (not charging); LOW =
  // charging. Records transitions to drive the flash (fault) detector.
  void updateChargeStatus(bool level_high, std::uint32_t t_ms) {
    const bool asserted = !level_high;  // LOW asserted
    if (have_chg_ && asserted != chg_asserted_) pushEdge(t_ms);
    chg_asserted_ = asserted;
    have_chg_ = true;
    last_ms_ = t_ms;
    evaluateFlash(t_ms);
  }

  bool docked() const { return dock_asserted_; }      // DOCK_DET LOW
  bool charging() const { return chg_asserted_; }      // CHG_STAT LOW (steady)

  // --- Safety policy (Rev B) ---
  // A docked node must not arm, and must inhibit its transmitter.
  bool mayArm() const { return !dock_asserted_; }
  bool transmitInhibited() const { return dock_asserted_; }

  // CHG_STAT flashing ~2 Hz => charger safety-timer fault.
  bool chargerTimerFault() const { return charger_fault_; }

  void reset() {
    dock_asserted_ = false;
    chg_asserted_ = false;
    have_chg_ = false;
    charger_fault_ = false;
    edge_count_ = 0;
    edge_head_ = 0;
    last_ms_ = 0;
  }

 private:
  static constexpr std::uint8_t kEdgeRing = 8;

  void pushEdge(std::uint32_t t_ms) {
    edge_ms_[edge_head_] = t_ms;
    edge_head_ = static_cast<std::uint8_t>((edge_head_ + 1) % kEdgeRing);
    if (edge_count_ < kEdgeRing) ++edge_count_;
  }

  void evaluateFlash(std::uint32_t t_ms) {
    std::uint8_t recent = 0;
    for (std::uint8_t i = 0; i < edge_count_; ++i) {
      const std::uint32_t when = edge_ms_[(edge_head_ + kEdgeRing - 1 - i) % kEdgeRing];
      if (t_ms - when <= kFlashWindowMs) ++recent;
    }
    charger_fault_ = (recent >= kFlashEdges);
  }

  bool dock_asserted_ = false;
  bool chg_asserted_ = false;
  bool have_chg_ = false;
  bool charger_fault_ = false;
  std::uint32_t edge_ms_[kEdgeRing] = {0};
  std::uint8_t edge_count_ = 0;
  std::uint8_t edge_head_ = 0;
  std::uint32_t last_ms_ = 0;
};

}  // namespace adis
