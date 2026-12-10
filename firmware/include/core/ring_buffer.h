// ADIS ADR firmware — core/ring_buffer.h
//
// Fixed-capacity, single-producer / single-consumer ring buffer.
//
// Design rules this satisfies (see firmware/CLAUDE.md):
//   - No heap: storage is an in-class array sized at compile time.
//   - The sampling path (producer, high priority) only ever calls push().
//   - The drain path (consumer, lower priority) only ever calls pop().
//   - Never drop a sample silently: a failed push() increments overruns(),
//     which the logger must persist into the file (Rule 4).
//
// Pre-trigger use: the consumer continuously pops-and-discards to hold a
// rolling window ~PRETRIGGER_S deep; on a trigger it flushes the window then
// keeps draining to SD. Because the consumer is always draining, the buffer
// never fills in normal operation, so drop-on-full (not overwrite-oldest) is
// the right policy and any overrun is a genuine fault worth counting.
//
// Concurrency note: on the Teensy this is written from an IntervalTimer / DRDY
// ISR (producer) and drained from the main task (consumer). With exactly one
// producer and one consumer, head_ is owned by the producer and tail_ by the
// consumer, so this index-based SPSC buffer is correct without a lock PROVIDED
// head_/tail_ are read/written atomically; a 32-bit aligned load/store is
// atomic on the Cortex-M7. The logic is identical single-threaded, so the host
// unit tests exercise exactly the same code.

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {

template <typename T, std::size_t Capacity>
class RingBuffer {
  static_assert(Capacity > 0, "RingBuffer capacity must be > 0");

 public:
  using value_type = T;

  bool push(const T& value) {
    const std::size_t next = advance(head_);
    if (next == tail_) {  // full
      ++overruns_;
      return false;
    }
    buffer_[head_] = value;
    head_ = next;
    ++pushed_;
    const std::size_t sz = size();
    if (sz > high_water_) high_water_ = sz;
    return true;
  }

  bool pop(T& out) {
    if (tail_ == head_) return false;  // empty
    out = buffer_[tail_];
    tail_ = advance(tail_);
    ++popped_;
    return true;
  }

  bool empty() const { return head_ == tail_; }
  bool full() const { return advance(head_) == tail_; }

  std::size_t size() const { return (head_ + kStorage - tail_) % kStorage; }

  static constexpr std::size_t capacity() { return Capacity; }
  static constexpr std::size_t storageBytes() { return sizeof(T) * kStorage; }

  // Rejected pushes (buffer full). The logger must write this into the log so
  // dropped samples are never silent (Rule 4).
  std::uint32_t overruns() const { return overruns_; }
  std::uint64_t pushed() const { return pushed_; }
  std::uint64_t popped() const { return popped_; }
  std::size_t high_water() const { return high_water_; }

  void reset() {
    head_ = tail_ = 0;
    overruns_ = 0;
    pushed_ = popped_ = 0;
    high_water_ = 0;
  }

 private:
  // One slot is kept empty to distinguish full from empty, so usable capacity
  // is Capacity and the backing store is Capacity + 1.
  static constexpr std::size_t kStorage = Capacity + 1;

  static std::size_t advance(std::size_t index) { return (index + 1) % kStorage; }

  T buffer_[kStorage]{};
  std::size_t head_ = 0;  // owned by producer
  std::size_t tail_ = 0;  // owned by consumer
  std::uint32_t overruns_ = 0;
  std::uint64_t pushed_ = 0;
  std::uint64_t popped_ = 0;
  std::size_t high_water_ = 0;
};

}  // namespace adis
