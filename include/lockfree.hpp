#ifndef LOCKFREE_MPMC_HPP
#define LOCKFREE_MPMC_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <vector>

namespace lf {

/*
 * Bounded single-producer / single-consumer ring buffer.
 *
 * Memory ordering:
 *   - head_ is written only by the producer, read by the consumer.
 *   - tail_ is written only by the consumer, read by the producer.
 *   - The producer publishes the slot with a RELEASE store to head_ after writing
 *     the data, so the consumer that ACQUIREs head_ sees the data.
 *   - Symmetrically for tail_.
 *   - Each index is kept on its own cache line to avoid false sharing.
 */
template <typename T>
class SpscQueue {
public:
    explicit SpscQueue(std::size_t capacity)
        : capacity_(round_up_pow2(capacity)), mask_(capacity_ - 1),
          buf_(new T[capacity_]) {}

    ~SpscQueue() { delete[] buf_; }

    SpscQueue(const SpscQueue &) = delete;
    SpscQueue &operator=(const SpscQueue &) = delete;

    /* Producer side. Returns false if full. */
    bool push(const T &v)
    {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        const std::size_t tail = tail_cache_;
        if (head - tail == capacity_) {
            tail_cache_ = tail_.load(std::memory_order_acquire);
            if (head - tail_cache_ == capacity_)
                return false;
        }
        buf_[head & mask_] = v;
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    /* Consumer side. Returns nullopt if empty. */
    std::optional<T> pop()
    {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        const std::size_t head = head_cache_;
        if (tail == head) {
            head_cache_ = head_.load(std::memory_order_acquire);
            if (tail == head_cache_)
                return std::nullopt;
        }
        T v = buf_[tail & mask_];
        tail_.store(tail + 1, std::memory_order_release);
        return v;
    }

private:
    static std::size_t round_up_pow2(std::size_t n)
    {
        std::size_t p = 1;
        while (p < n) p <<= 1;
        return p;
    }

    const std::size_t capacity_;
    const std::size_t mask_;
    T *buf_;

    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
    /* Cached views of the other index, not shared between threads. */
    alignas(64) std::size_t head_cache_{0};
    alignas(64) std::size_t tail_cache_{0};
};

/*
 * Bounded multi-producer / multi-consumer queue (Vyukov's algorithm).
 *
 * Each cell carries a sequence number. A slot is free when seq == pos, and has
 * been published when seq == pos + 1. That single counter replaces a lock:
 *
 *   enqueue:
 *     pos = enqueue_.fetch_add(1)          (relaxed; we own this slot)
 *     wait until cell.seq == pos           (acquire)
 *     write data
 *     cell.seq.store(pos + 1, release)     (publish)
 *
 *   dequeue:
 *     pos = dequeue_.fetch_add(1)
 *     wait until cell.seq == pos + 1       (acquire)
 *     read data
 *     cell.seq.store(pos + capacity, release)  (free for the next lap)
 *
 * The head/tail pointers wrap; capacity must be a power of two so the wrap is a
 * mask. This is lock-free (not wait-free): a stalled thread can delay others but
 * cannot deadlock them.
 */
template <typename T>
class MpmcQueue {
public:
    explicit MpmcQueue(std::size_t capacity)
        : capacity_(round_up_pow2(capacity)), mask_(capacity_ - 1),
          buffer_(new Cell[capacity_])
    {
        for (std::size_t i = 0; i < capacity_; i++)
            buffer_[i].seq.store(i, std::memory_order_relaxed);
    }

    ~MpmcQueue() { delete[] buffer_; }

    MpmcQueue(const MpmcQueue &) = delete;
    MpmcQueue &operator=(const MpmcQueue &) = delete;

    bool push(const T &v)
    {
        Cell *cell;
        std::size_t pos = enqueue_.load(std::memory_order_relaxed);
        for (;;) {
            cell = &buffer_[pos & mask_];
            std::size_t seq = cell->seq.load(std::memory_order_acquire);
            intptr_t dif = (intptr_t)seq - (intptr_t)pos;
            if (dif == 0) {
                if (enqueue_.compare_exchange_weak(pos, pos + 1,
                                                   std::memory_order_relaxed))
                    break;
            } else if (dif < 0) {
                return false; /* full */
            } else {
                pos = enqueue_.load(std::memory_order_relaxed);
            }
        }
        cell->data = v;
        cell->seq.store(pos + 1, std::memory_order_release);
        return true;
    }

    std::optional<T> pop()
    {
        Cell *cell;
        std::size_t pos = dequeue_.load(std::memory_order_relaxed);
        for (;;) {
            cell = &buffer_[pos & mask_];
            std::size_t seq = cell->seq.load(std::memory_order_acquire);
            intptr_t dif = (intptr_t)seq - (intptr_t)(pos + 1);
            if (dif == 0) {
                if (dequeue_.compare_exchange_weak(pos, pos + 1,
                                                   std::memory_order_relaxed))
                    break;
            } else if (dif < 0) {
                return std::nullopt; /* empty */
            } else {
                pos = dequeue_.load(std::memory_order_relaxed);
            }
        }
        T v = cell->data;
        cell->seq.store(pos + capacity_, std::memory_order_release);
        return v;
    }

    std::size_t capacity() const { return capacity_; }

private:
    static std::size_t round_up_pow2(std::size_t n)
    {
        std::size_t p = 1;
        while (p < n) p <<= 1;
        return p;
    }

    struct Cell {
        std::atomic<std::size_t> seq;
        T data;
    };

    const std::size_t capacity_;
    const std::size_t mask_;
    Cell *buffer_;

    alignas(64) std::atomic<std::size_t> enqueue_{0};
    alignas(64) std::atomic<std::size_t> dequeue_{0};
};

} // namespace lf

#endif /* LOCKFREE_MPMC_HPP */
