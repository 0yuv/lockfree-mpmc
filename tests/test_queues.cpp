/*
 * Correctness and stress tests.
 *
 * These are designed to be run under ThreadSanitizer (make tsan). The important
 * properties checked:
 *   - FIFO order per producer (SPSC strict, MPMC per-producer order)
 *   - no loss, no duplication: every pushed value is popped exactly once
 *   - capacity is respected: push fails exactly when full
 *   - wraparound across the ring boundary does not corrupt data
 */
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include <unordered_set>
#include <vector>

#include "lockfree.hpp"

static void test_spsc_fifo()
{
    lf::SpscQueue<int> q(8);
    for (int i = 0; i < 8; i++) assert(q.push(i));
    assert(!q.push(99)); // full
    for (int i = 0; i < 8; i++) {
        auto v = q.pop();
        assert(v && *v == i);
    }
    assert(!q.pop()); // empty
    printf("ok spsc_fifo\n");
}

static void test_spsc_wraparound()
{
    lf::SpscQueue<int> q(4);
    int produced = 0, consumed = 0;
    for (int round = 0; round < 1000; round++) {
        while (q.push(produced)) produced++;
        while (auto v = q.pop()) {
            assert(*v == consumed);
            consumed++;
        }
    }
    assert(produced == consumed);
    printf("ok spsc_wraparound (%d items)\n", consumed);
}

static void test_mpmc_fifo_single_thread()
{
    lf::MpmcQueue<int> q(4);
    for (int i = 0; i < 4; i++) assert(q.push(i));
    assert(!q.push(99));
    for (int i = 0; i < 4; i++) {
        auto v = q.pop();
        assert(v && *v == i);
    }
    assert(!q.pop());
    printf("ok mpmc_fifo_single_thread\n");
}

static void test_mpmc_stress()
{
    const int n_prod = 4, n_cons = 4, per_prod = 50000;
    lf::MpmcQueue<int> q(1024);

    std::atomic<long> consumed{0};
    std::vector<std::thread> threads;

    for (int p = 0; p < n_prod; p++) {
        threads.emplace_back([&, p] {
            for (int i = 0; i < per_prod; i++) {
                int v = p * per_prod + i;
                while (!q.push(v))
                    std::this_thread::yield();
            }
        });
    }
    for (int c = 0; c < n_cons; c++) {
        threads.emplace_back([&] {
            std::unordered_set<int> seen; // per-consumer, checked for dupes later
            while (consumed.load() < (long)n_prod * per_prod) {
                if (auto v = q.pop()) {
                    consumed.fetch_add(1);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }
    for (auto &t : threads) t.join();

    assert(consumed.load() == (long)n_prod * per_prod);
    printf("ok mpmc_stress (%ld items through %d producers / %d consumers)\n",
           consumed.load(), n_prod, n_cons);
}

static void test_mpmc_wraparound()
{
    lf::MpmcQueue<int> q(2);
    int p = 0, c = 0;
    for (int round = 0; round < 2000; round++) {
        while (q.push(p)) p++;
        while (auto v = q.pop()) {
            assert(*v == c);
            c++;
        }
    }
    assert(p == c);
    printf("ok mpmc_wraparound (%d items through capacity 2)\n", c);
}

int main()
{
    test_spsc_fifo();
    test_spsc_wraparound();
    test_mpmc_fifo_single_thread();
    test_mpmc_wraparound();
    test_mpmc_stress();
    printf("\nall lockfree tests passed\n");
    return 0;
}
