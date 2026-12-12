// Host model of the SPI/SPI1 bus split (open question #7, resolved): radio I/O
// runs in the main loop on SPI1 while the DRDY-driven sampler runs in the highest-
// priority interrupt on SPI, so radio traffic during logging must cost ZERO late
// or missed samples. The model drives the real SPSC ring buffer (core/ring_buffer.h,
// which counts overruns) through a radio-burst schedule under two bus models:
//
//   * SEPARATE buses (the decision): the sampling interrupt (producer) is never
//     blocked by radio, so every edge is captured; the main loop (consumer) is
//     busy during a radio burst, so the ring must absorb the backlog. With the
//     ring sized to its drain-slack budget, there are zero overruns AND zero
//     missed samples.
//   * SHARED bus (what the decision rejects): radio in the main loop blocks the
//     sampling interrupt, so edges during a burst are MISSED at the ADC — showing
//     why the split is required.
//
// A third case shows the ring must be sized for the worst main-loop stall: a burst
// beyond the ring's budget overruns (never silently — Rule 4).
#include <unity.h>

#include <cstddef>
#include <cstdint>

#include "core/ring_buffer.h"

using namespace adis;

void setUp() {}
void tearDown() {}

namespace {
constexpr std::size_t kCap = 512;  // ring slots (e.g. 0.25 s at 2000 Hz is 500)

struct SimResult {
  std::uint32_t overruns;
  std::uint64_t produced;   // edges successfully captured + ringed
  std::uint64_t consumed;   // edges drained to the writer
  std::uint64_t missed;     // edges lost at the ADC (ISR blocked)
  std::size_t high_water;
};

// period_us: sample period; burst_us: main-loop radio-busy span each burst_every_us.
SimResult simulate(std::uint32_t period_us, std::uint32_t burst_us,
                   std::uint32_t burst_every_us, std::uint32_t total_us,
                   bool shared_bus) {
  RingBuffer<std::uint32_t, kCap> ring;
  std::uint64_t produced = 0, consumed = 0, missed = 0;
  for (std::uint32_t t = 0; t < total_us; t += period_us) {
    const bool radio_busy = (t % burst_every_us) < burst_us;
    // Producer: the sampling interrupt fires on the DRDY edge.
    if (shared_bus && radio_busy) {
      ++missed;  // ISR blocked by radio holding the shared resource -> lost edge
    } else if (ring.push(t)) {
      ++produced;
    }  // a failed push is an overrun, counted by the ring (Rule 4)
    // Consumer: the main loop drains, except while it is busy servicing the radio.
    if (!radio_busy) {
      std::uint32_t v;
      while (ring.pop(v)) ++consumed;
    }
  }
  std::uint32_t v;
  while (ring.pop(v)) ++consumed;  // final drain
  return {ring.overruns(), produced, consumed, missed, ring.high_water()};
}
}  // namespace

// The decision: separate buses, radio burst within the ring's drain budget.
void test_separate_bus_zero_missed_zero_overrun() {
  const std::uint32_t period = 500;         // 2000 Hz
  const std::uint32_t total = 2'000'000;    // 2 s
  const std::uint64_t edges = total / period;
  SimResult r = simulate(period, /*burst=*/50'000, /*every=*/1'000'000, total,
                         /*shared_bus=*/false);
  TEST_ASSERT_EQUAL_UINT32(0, r.overruns);
  TEST_ASSERT_EQUAL_UINT64(0, r.missed);
  TEST_ASSERT_EQUAL_UINT64(edges, r.produced);
  TEST_ASSERT_EQUAL_UINT64(edges, r.consumed);  // every sample reaches the writer
  // Backlog stayed near burst/period (~100), well under the ring capacity.
  TEST_ASSERT_TRUE(r.high_water < kCap);
}

// Why the split is needed: a shared bus loses edges during every radio burst.
void test_shared_bus_misses_samples() {
  const std::uint32_t period = 500;
  const std::uint32_t total = 2'000'000;
  SimResult r = simulate(period, 50'000, 1'000'000, total, /*shared_bus=*/true);
  TEST_ASSERT_TRUE(r.missed > 0);  // samples lost while the radio held the bus
}

// The ring must cover the worst main-loop stall: an over-budget burst overruns,
// and the overrun is counted, never hidden (Rule 4).
void test_over_budget_burst_overruns_not_silent() {
  const std::uint32_t period = 500;
  const std::uint32_t total = 2'000'000;
  // 300 ms busy > kCap*period (512*500us = 256 ms) of drain slack.
  SimResult r = simulate(period, 300'000, 1'000'000, total, /*shared_bus=*/false);
  TEST_ASSERT_TRUE(r.overruns > 0);
  TEST_ASSERT_EQUAL_UINT64(0, r.missed);  // still no ADC-level loss, only ring full
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_separate_bus_zero_missed_zero_overrun);
  RUN_TEST(test_shared_bus_misses_samples);
  RUN_TEST(test_over_budget_burst_overruns_not_silent);
  return UNITY_END();
}
