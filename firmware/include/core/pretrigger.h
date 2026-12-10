// ADIS ADR firmware — core/pretrigger.h
//
// Fixed-size pre-trigger history (Rule 7). Every sample taken before a trigger
// is pushed here; the newest `Capacity` samples are retained, oldest discarded.
// On trigger the firmware flushes this window to the writer (oldest→newest),
// then streams live samples. Lives in the main-loop (consumer) context, so it
// is NOT interrupt-shared and needs no atomics.
//
// Guarantees exercised by the tests:
//   - never holds more than Capacity samples;
//   - once Capacity samples have been pushed it holds exactly Capacity;
//   - forEach()/copyOut() yield them in time order (oldest first), which for a
//     monotonic sampler means ascending timestamp / sequence.

#pragma once

#include <cstddef>
#include <cstdint>

namespace adis {

template <typename T, std::size_t Capacity>
class PreTrigger {
  static_assert(Capacity > 0, "PreTrigger capacity must be > 0");

 public:
  void push(const T& value) {
    buffer_[head_] = value;
    head_ = (head_ + 1) % Capacity;
    if (count_ < Capacity) {
      ++count_;
    } else {
      // Full: tail follows head, oldest sample is overwritten.
      tail_ = (tail_ + 1) % Capacity;
    }
  }

  std::size_t size() const { return count_; }
  bool full() const { return count_ == Capacity; }
  static constexpr std::size_t capacity() { return Capacity; }

  void clear() {
    head_ = tail_ = count_ = 0;
  }

  // Visit retained samples oldest → newest.
  template <typename Fn>
  void forEach(Fn&& fn) const {
    std::size_t idx = tail_;
    for (std::size_t i = 0; i < count_; ++i) {
      fn(buffer_[idx]);
      idx = (idx + 1) % Capacity;
    }
  }

  // Copy retained samples (oldest → newest) into out[0..size()); returns count.
  std::size_t copyOut(T* out, std::size_t out_cap) const {
    std::size_t n = 0;
    std::size_t idx = tail_;
    for (std::size_t i = 0; i < count_ && n < out_cap; ++i) {
      out[n++] = buffer_[idx];
      idx = (idx + 1) % Capacity;
    }
    return n;
  }

 private:
  T buffer_[Capacity]{};
  std::size_t head_ = 0;   // next write position
  std::size_t tail_ = 0;   // oldest retained position
  std::size_t count_ = 0;  // number retained (<= Capacity)
};

}  // namespace adis
