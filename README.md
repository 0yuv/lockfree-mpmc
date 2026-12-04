# lockfree-mpmc

Bounded lock-free queues in C++20, SPSC ring buffer and a Vyukov MPMC queue, with the memory ordering justified per field, ThreadSanitizer-clean, and
benchmarked against a mutex under increasing contention.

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

## Prior art and what is not new

Vyukov's bounded MPMC queue is well known, as is the SPSC ring. This is not a new
algorithm. The contribution is a carefully documented, TSAN-verified, honestly
benchmarked implementation that shows the contention cliff rather than the best
case.

## Why this matters, in plain terms

When several parts of a program pass data to each other, the usual approach is a
lock: one side holds it while the other waits. Locks are simple but they can stall
everything.

A lock free queue avoids that. Instead of a lock, threads coordinate with small
atomic operations, so nothing has to wait its turn. This project implements two
versions, including the standard multi thread algorithm, and proves it with a tool
that detects threading bugs.

The measurement is the interesting part. With one producer and one consumer it is
about five times faster than a lock. With four of each it is only about 1.3 times
faster, because every thread now fights over the same two small counters. The win
shrinks as contention grows. Lock free code is not automatically fast, and this
shows exactly where the advantage evaporates.

What it does not do: it does not scale to very high thread counts without a
different design, and it is compared against a simple lock, not the strongest
possible one.

## Limits

- Bounded only (fixed capacity, power of two).
- No per-thread sharding, so contention caps scaling at high thread counts.
- Mutex baseline is a `std::deque`; a ring-buffer mutex would be a stronger
  comparison and is future work.
- One CPU; not a portability claim.
