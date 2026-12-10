// Host unit tests for the pre-trigger history window (core/pretrigger.h).
// Verifies the two guarantees the firmware relies on (Rule 7):
//   - it never holds more than Capacity samples, and holds exactly Capacity once
//     at least Capacity have been pushed (the "right length");
//   - forEach()/copyOut() yield the retained samples in time order, oldest
//     first, which for a monotonic sampler is ascending timestamp.
#include <unity.h>

#include <cstdint>
#include <vector>

#include "core/pretrigger.h"

using adis::PreTrigger;

void setUp() {}
void tearDown() {}

struct Stamped {
  std::int64_t t_us = 0;
  int seq = 0;
};

void test_length_grows_then_caps() {
  PreTrigger<Stamped, 4> pt;
  TEST_ASSERT_EQUAL_UINT32(0, pt.size());
  TEST_ASSERT_FALSE(pt.full());

  pt.push({10, 0});
  pt.push({20, 1});
  TEST_ASSERT_EQUAL_UINT32(2, pt.size());  // partial: grows
  TEST_ASSERT_FALSE(pt.full());

  pt.push({30, 2});
  pt.push({40, 3});
  TEST_ASSERT_EQUAL_UINT32(4, pt.size());  // exactly Capacity
  TEST_ASSERT_TRUE(pt.full());

  // Further pushes overwrite the oldest; size stays at Capacity.
  pt.push({50, 4});
  pt.push({60, 5});
  TEST_ASSERT_EQUAL_UINT32(4, pt.size());
  TEST_ASSERT_TRUE(pt.full());
}

void test_foreach_is_oldest_to_newest() {
  PreTrigger<Stamped, 4> pt;
  for (int i = 0; i < 6; ++i) pt.push({10 * (i + 1), i});  // 10..60, keep last 4

  std::vector<std::int64_t> seen;
  std::int64_t prev = -1;
  pt.forEach([&](const Stamped& s) {
    TEST_ASSERT_TRUE(s.t_us > prev);  // strictly ascending (time order)
    prev = s.t_us;
    seen.push_back(s.t_us);
  });
  // The four newest, in order: 30,40,50,60.
  TEST_ASSERT_EQUAL_UINT32(4, seen.size());
  TEST_ASSERT_EQUAL_INT64(30, seen[0]);
  TEST_ASSERT_EQUAL_INT64(40, seen[1]);
  TEST_ASSERT_EQUAL_INT64(50, seen[2]);
  TEST_ASSERT_EQUAL_INT64(60, seen[3]);
}

void test_copyout_length_and_order() {
  PreTrigger<Stamped, 3> pt;
  pt.push({100, 0});
  pt.push({200, 1});

  Stamped out[3];
  std::size_t n = pt.copyOut(out, 3);
  TEST_ASSERT_EQUAL_UINT32(2, n);  // right length when partially filled
  TEST_ASSERT_EQUAL_INT64(100, out[0].t_us);
  TEST_ASSERT_EQUAL_INT64(200, out[1].t_us);

  pt.push({300, 2});
  pt.push({400, 3});  // overwrites 100
  n = pt.copyOut(out, 3);
  TEST_ASSERT_EQUAL_UINT32(3, n);
  TEST_ASSERT_EQUAL_INT64(200, out[0].t_us);
  TEST_ASSERT_EQUAL_INT64(300, out[1].t_us);
  TEST_ASSERT_EQUAL_INT64(400, out[2].t_us);
}

void test_clear_empties() {
  PreTrigger<Stamped, 3> pt;
  pt.push({1, 0});
  pt.push({2, 1});
  pt.clear();
  TEST_ASSERT_EQUAL_UINT32(0, pt.size());
  TEST_ASSERT_FALSE(pt.full());
  std::size_t visited = 0;
  pt.forEach([&](const Stamped&) { ++visited; });
  TEST_ASSERT_EQUAL_UINT32(0, visited);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_length_grows_then_caps);
  RUN_TEST(test_foreach_is_oldest_to_newest);
  RUN_TEST(test_copyout_length_and_order);
  RUN_TEST(test_clear_empties);
  return UNITY_END();
}
