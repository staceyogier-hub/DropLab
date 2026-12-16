// Host unit tests for adis::RingBuffer
#include <unity.h>

#include "core/ring_buffer.h"

using adis::RingBuffer;

void setUp() {}
void tearDown() {}

void test_empty_on_construction() {
  RingBuffer<int, 4> rb;
  TEST_ASSERT_TRUE(rb.empty());
  TEST_ASSERT_FALSE(rb.full());
  TEST_ASSERT_EQUAL_UINT32(0, rb.size());
  TEST_ASSERT_EQUAL_UINT32(4, rb.capacity());
}

void test_push_pop_fifo_order() {
  RingBuffer<int, 4> rb;
  TEST_ASSERT_TRUE(rb.push(10));
  TEST_ASSERT_TRUE(rb.push(20));
  TEST_ASSERT_TRUE(rb.push(30));
  TEST_ASSERT_EQUAL_UINT32(3, rb.size());

  int v = 0;
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(10, v);
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(20, v);
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(30, v);
  TEST_ASSERT_FALSE(rb.pop(v));  // empty
}

void test_full_and_overruns_counted() {
  RingBuffer<int, 3> rb;  // usable capacity 3
  TEST_ASSERT_TRUE(rb.push(1));
  TEST_ASSERT_TRUE(rb.push(2));
  TEST_ASSERT_TRUE(rb.push(3));
  TEST_ASSERT_TRUE(rb.full());
  // Next two pushes must fail and be counted, never silently dropped (Rule 4).
  TEST_ASSERT_FALSE(rb.push(4));
  TEST_ASSERT_FALSE(rb.push(5));
  TEST_ASSERT_EQUAL_UINT32(2, rb.overruns());
  TEST_ASSERT_EQUAL_UINT32(3, rb.size());
}

void test_wraparound() {
  RingBuffer<int, 3> rb;
  for (int i = 0; i < 3; ++i) TEST_ASSERT_TRUE(rb.push(i));
  int v = 0;
  TEST_ASSERT_TRUE(rb.pop(v));  // frees one slot
  TEST_ASSERT_EQUAL_INT(0, v);
  TEST_ASSERT_TRUE(rb.push(99));  // wraps into freed slot
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(1, v);
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(2, v);
  TEST_ASSERT_TRUE(rb.pop(v));
  TEST_ASSERT_EQUAL_INT(99, v);
  TEST_ASSERT_TRUE(rb.empty());
}

void test_high_water_and_counts() {
  RingBuffer<int, 8> rb;
  for (int i = 0; i < 5; ++i) rb.push(i);
  int v = 0;
  rb.pop(v);
  rb.pop(v);
  rb.push(100);
  TEST_ASSERT_EQUAL_UINT32(5, rb.high_water());  // peak occupancy was 5
  TEST_ASSERT_EQUAL_UINT64(6, rb.pushed());
  TEST_ASSERT_EQUAL_UINT64(2, rb.popped());
}

void test_reset() {
  RingBuffer<int, 3> rb;
  rb.push(1);
  rb.push(2);
  rb.push(3);
  rb.push(4);  // overrun
  rb.reset();
  TEST_ASSERT_TRUE(rb.empty());
  TEST_ASSERT_EQUAL_UINT32(0, rb.overruns());
  TEST_ASSERT_EQUAL_UINT64(0, rb.pushed());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_on_construction);
  RUN_TEST(test_push_pop_fifo_order);
  RUN_TEST(test_full_and_overruns_counted);
  RUN_TEST(test_wraparound);
  RUN_TEST(test_high_water_and_counts);
  RUN_TEST(test_reset);
  return UNITY_END();
}
