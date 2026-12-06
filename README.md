# lockfree-mpmc

Bounded lock-free queues in C++20, SPSC ring buffer and a Vyukov MPMC queue, with the memory ordering justified per field, ThreadSanitizer-clean, and
benchmarked against a mutex under increasing contention.

5x faster than a mutex at one producer and consumer, collapsing to 1.3x at four and four.

## Results

AMD Ryzen 3 7320U (8 logical cores), `-O3`, two runs.

| Threads (P/C) | Lock-free | Mutex | Speedup |
|---|---|---|---|
| 1 / 1 | 50.9 M ops/s | 10.4 M ops/s | **4.88×** |
| 2 / 2 | 13.7 M ops/s | 10.5 M ops/s | 1.30× |
| 4 / 4 | 11.8 M ops/s | 9.0 M ops/s | 1.31× |

SPSC round-trip latency: **p50 0.16 µs, p99 0.21 µs** (p99.9 noisy under desktop
scheduling).

### The finding: the advantage collapses under contention

At 1 producer / 1 consumer the queue is ~4.9× faster than a mutex. At 4/4 it is
only ~1.3× faster. Every producer and consumer CASes the same two atomic counters,
so as threads increase the bottleneck shifts from *locking* to *cache-line
contention*. Lock-free is not a free win, and this benchmark shows exactly where
the win disappears.

## Verification

- `make test`, 5 tests: FIFO order, full/empty boundaries, ring wraparound over
  1,000 laps, MPMC through capacity 2, and a 200,000-item 4-producer/4-consumer
  stress run.
- `make tsan`, **zero data races** under ThreadSanitizer. (TSAN needs ASLR off on
  this kernel; the Makefile runs it under `setarch -R` automatically.)

## What is in the code

- `lf::SpscQueue<T>`, two indices, each on its own cache line; producer caches
  the consumer index so it hits ~50 M ops/s.
- `lf::MpmcQueue<T>`, Vyukov's algorithm: per-cell sequence numbers replace the
  lock, so multiple threads claim unique slots with one atomic counter.
- `bench/bench.cpp`, throughput vs a mutex-deque baseline, plus SPSC latency
  percentiles.

## Reproduce

```
make test     # correctness
make tsan     # data-race check (setarch -R)
make bench    # throughput + latency
```

## Related work

Vyukov's bounded MPMC queue and the single-producer single-consumer ring are well
known (Vyukov 2010). The contribution is a documented, TSAN-verified implementation
and a benchmark that reports the contention cliff rather than the best case.

## Where the lock-free advantage ends

When parts of a program pass data to each other, the usual approach is a lock: one side
holds it while the other waits. Locks are simple and they stall everything.

A lock-free queue avoids that. Threads coordinate with small atomic operations, so
nothing waits its turn. This implements two versions, including the standard
multi-thread algorithm, and proves them with a data-race detector.

The measurement is the result. With one producer and one consumer it is about **5x
faster than a lock**. With four of each it is only about **1.3x**, because every thread
now fights over the same two small counters. The win shrinks as contention grows.
Lock-free is not automatically fast, and this pins exactly where the advantage
evaporates.

## Scope

Bounded only (fixed capacity, power of two). No per-thread sharding, so contention caps
scaling at high thread counts. The mutex baseline is a `std::deque`; a ring-buffer mutex
is a stronger comparison and future work. One CPU, not a portability claim.
