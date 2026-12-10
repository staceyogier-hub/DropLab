// ADIS ADR firmware — core/ring_buffer.h
//
// Fixed-capacity, single-producer / single-consumer ring buffer sitting between
// the sampling context (producer) and the writer (consumer).
//
// Concurrency contract (Rule 3):
//   - Exactly ONE producer calls push() — on target this is the sampling ISR.
//   - Exactly ONE consumer calls pop() — on target this is the main loop.
//   - head_ is owned by the producer, tail_ by the consumer. On the Cortex-M7 a
//     naturally-aligned 32-bit load/store is atomic, so no lock is needed; the
//     indices are declared volatile and the data write is ordered before the
//     index publish with std::atomic_signal_fence (which blocks compiler
//     reordering between the ISR and main-loop contexts on a single core).
//   - A failed push() (buffer full) increments overruns_ and returns false.
//     Overruns are counted, never hidden (Rule 4); the writer records the count.
//
// The logic is identical single-threaded, so the host unit tests exercise the
// same code path.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace adis {

template <typename T, std::size_t Capacity>
class RingBuffer {
  static_assert(Capacity > 0, "RingBuffer capacity must be > 0");

 public:
  using value_type = T;

  // Producer context only.
  bool push(const T& value) {
    const std::size_t head = head_;
    const std::size_t next = advance(head);
    if (next == tail_) {  // full
      ++overruns_;
      return false;
    }
    buffer_[head] = value;
    std::atomic_signal_fence(std::memory_order_release);  // data before index
    head_ = next;
    ++pushed_;
    const std::size_t sz = size();
    if (sz > high_water_) high_water_ = sz;
    return true;
  }

  // Consumer context only.
  bool pop(T& out) {
    const std::size_t tail = tail_;
    if (tail == head_) return false;  // empty
    std::atomic_signal_fence(std::memory_order_acquire);  // index before data
    out = buffer_[tail];
    tail_ = advance(tail);
    ++popped_;
    return true;
  }

  bool empty() const { return head_ == tail_; }
  bool full() const { return advance(head_) == tail_; }

  std::size_t size() const { return (head_ + kStorage - tail_) % kStorage; }

  static constexpr std::size_t capacity() { return Capacity; }
  static constexpr std::size_t storageBytes() { return sizeof(T) * kStorage; }

  // Rejected pushes (buffer full). The writer persists this into the footer so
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
  // One slot kept empty to tell full from empty; backing store is Capacity + 1.
  static constexpr std::size_t kStorage = Capacity + 1;
  static std::size_t advance(std::size_t index) { return (index + 1) % kStorage; }

  T buffer_[kStorage]{};
  volatile std::size_t head_ = 0;      // owned by producer
  volatile std::size_t tail_ = 0;      // owned by consumer
  volatile std::uint32_t overruns_ = 0;  // producer writes, consumer reads
  volatile std::size_t high_water_ = 0;
  std::uint64_t pushed_ = 0;  // producer-only bookkeeping
  std::uint64_t popped_ = 0;  // consumer-only bookkeeping
};

}  // namespace adis
