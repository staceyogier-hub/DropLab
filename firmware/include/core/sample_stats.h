// ADIS ADR firmware — core/sample_stats.h
//
// Pure per-sample reductions used by the trigger path (Rule 7). main.cpp feeds
// each drained sample through these to get the scalars the NodeController tests
// against the thresholds; the same helpers are used in the host tests so the
// "a tension spike on one channel alone triggers" case is exercised end to end.
// Framework-free and header-only (Rules 3/9 — cheap, no heap, no I/O).

#pragma once

#include <cmath>
#include <cstdint>

namespace adis {

// Resultant (magnitude) of a 3-axis acceleration in g.
inline float resultantG(const float g[3]) {
  return std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
}

// Largest tension across the `n` active load channels (raw kN; tension is a
// positive load). `which` is set to the index of that channel. Returns 0 for
// n == 0. This is what lets a spike on a single channel trigger the whole node.
inline float maxTensionKn(const float* kN, std::uint8_t n, std::uint8_t& which) {
  which = 0;
  float best = 0.0f;
  for (std::uint8_t i = 0; i < n; ++i) {
    if (kN[i] > best) {
      best = kN[i];
      which = i;
    }
  }
  return best;
}

}  // namespace adis
