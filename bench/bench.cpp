/*
 * Throughput and latency benchmark.
 *
 * Compares the lock-free MPMC queue against a mutex-guarded std::deque under the
 * same producer/consumer load, and measures SPSC tail latency.
 *
 * The honest framing: lock-free is not automatically faster. Under contention it
 * often wins on throughput but can lose on tail latency. Both are measured here.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "lockfree.hpp"

using Clock = std::chrono::steady_clock;

static double now_s()
{
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

/* ---- mutex baseline ---------------------------------------------------- */

template <typename T>
class MutexQueue {
public:
    explicit MutexQueue(std::size_t cap) : cap_(cap) {}
    bool push(const T &v)
    {
        std::lock_guard<std::mutex> lk(m_);
        if (q_.size() >= cap_) return false;
        q_.push_back(v);
        return true;
    }
    bool pop(T &out)
    {
        std::lock_guard<std::mutex> lk(m_);
        if (q_.empty()) return false;
        out = q_.front();
        q_.pop_front();
        return true;
    }

private:
    std::mutex m_;
    std::deque<T> q_;
    std::size_t cap_;
};

/* ---- throughput: N producers, N consumers ----------------------------- */

template <typename PushFn, typename PopFn>
static double throughput_mpmc(int n_prod, int n_cons, long per_prod,
                              PushFn push, PopFn pop)
{
    std::atomic<long> consumed{0};
    const long total = (long)n_prod * per_prod;
    double t0 = now_s();
    std::vector<std::thread> threads;

    for (int p = 0; p < n_prod; p++)
        threads.emplace_back([&, p] {
            for (long i = 0; i < per_prod; i++) {
                long v = (long)p * per_prod + i;
                while (!push(v)) std::this_thread::yield();
            }
        });
    for (int c = 0; c < n_cons; c++)
        threads.emplace_back([&] {
            while (consumed.load(std::memory_order_relaxed) < total) {
                long dummy;
                if (pop(dummy)) consumed.fetch_add(1, std::memory_order_relaxed);
                else std::this_thread::yield();
            }
        });
    for (auto &t : threads) t.join();
    double dt = now_s() - t0;
    return (double)total / dt / 1e6; // million ops/sec
}

/* ---- SPSC round-trip latency ----------------------------------------- */

static void latency_spsc(int iters)
{
    lf::SpscQueue<long> to_worker(1024);
    lf::SpscQueue<double> to_main(1024);

    std::thread worker([&] {
        for (int i = 0; i < iters; i++) {
            auto v = to_worker.pop();
            while (!v) v = to_worker.pop();
            while (!to_main.push(*v != 0 ? 1.0 : 1.0)) {}
        }
    });

    std::vector<double> lat;
    lat.reserve(iters);
    for (int i = 0; i < iters; i++) {
        double a = now_s();
        while (!to_worker.push(i + 1)) {}
        while (!to_main.pop()) {}
        lat.push_back(now_s() - a);
    }
    worker.join();

    std::sort(lat.begin(), lat.end());
    auto pct = [&](double p) { return lat[(std::size_t)(p * (lat.size() - 1))] * 1e6; };
    printf("  spsc round-trip: p50 %.2f us  p90 %.2f us  p99 %.2f us  p99.9 %.2f us\n",
           pct(0.50), pct(0.90), pct(0.99), pct(0.999));
}

int main()
{
    const long PER = 250000;
    printf("cores: %u\n\n", std::thread::hardware_concurrency());

    for (int threads : {1, 2, 4}) {
        printf("producers=%d consumers=%d\n", threads, threads);

        lf::MpmcQueue<long> lfq(4096);
        double lf_mops = throughput_mpmc(
            threads, threads, PER,
            [&](long v) { return lfq.push(v); },
            [&](long &out) { auto v = lfq.pop(); if (!v) return false; out = *v; return true; });
        printf("  lock-free : %7.2f M ops/s\n", lf_mops);

        MutexQueue<long> mq(4096);
        double mtx_mops = throughput_mpmc(
            threads, threads, PER,
            [&](long v) { return mq.push(v); },
            [&](long &out) { return mq.pop(out); });
        printf("  mutex     : %7.2f M ops/s  (lock-free %.2fx)\n",
               mtx_mops, lf_mops / mtx_mops);
        printf("\n");
    }

    printf("latency\n");
    latency_spsc(200000);
    return 0;
}
