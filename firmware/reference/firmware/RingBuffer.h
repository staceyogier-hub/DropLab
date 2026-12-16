/* ============================================================================
   RingBuffer.h  —  fixed-size pre-trigger ring buffer
   ----------------------------------------------------------------------------
   Continuously overwrites the oldest sample so the most recent PRETRIGGER_S of
   data is always available the instant a trigger fires. On trigger, the held
   contents are flushed to the card ahead of live logging, so the pre-impact
   build-up is never lost regardless of exactly when the trigger occurs.
   ============================================================================ */
#ifndef ADR_RINGBUFFER_H
#define ADR_RINGBUFFER_H

#include <Arduino.h>

template <typename T, uint32_t N>
class RingBuffer {
public:
  RingBuffer() : head_(0), count_(0) {}

  inline void push(const T& v) {
    buf_[head_] = v;
    head_ = (head_ + 1) % N;
    if (count_ < N) count_++;
  }

  inline uint32_t size()  const { return count_; }
  inline bool     full()  const { return count_ == N; }
  inline void     clear()       { head_ = 0; count_ = 0; }

  // Visit oldest -> newest (use to flush pre-trigger data in chronological order)
  template <typename Fn>
  void forEach(Fn fn) const {
    if (count_ == 0) return;
    uint32_t idx = (head_ + N - count_) % N;     // oldest element
    for (uint32_t i = 0; i < count_; i++) {
      fn(buf_[idx]);
      idx = (idx + 1) % N;
    }
  }

private:
  T        buf_[N];
  uint32_t head_;
  uint32_t count_;
};

#endif // ADR_RINGBUFFER_H
