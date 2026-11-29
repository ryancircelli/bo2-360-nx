/**
 * @file        codegen/store_order_litmus_test.cpp
 * @brief       Host check: the store-order fence the code generator emits closes the reorder
 *
 * BO2's effect list (collector sub_822F4650 against its readers): the collector takes the list
 * (count 0 -> -1), finishes, runs the game's lwsync, stores the new first index and then count 0
 * as two plain stores. A reader that takes the list (count + 1) must see the new first index.
 * On arm64 the two stores can become visible out of order (about 1 in 230 collections on an
 * M-series core). The code generator now puts a release fence between them (store_order_fences).
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace {

struct alignas(64) Ring {
  std::atomic<int> pad0[6];
  std::atomic<int> first;       // +24: first active index
  std::atomic<int> pad1;
  std::atomic<int> first_free;  // same cache line: creators add to it
  char gap[2096 - 36];
  std::atomic<int> count;       // +2096: readers, -1 while the collector runs
  char gap2[60];
  std::atomic<int> gen;         // what the collector finished
};

struct Result {
  long collections = 0, reads = 0, stale = 0;
};

Result Run(bool fence, std::chrono::milliseconds time) {
  static Ring ring;
  ring.first = 0; ring.gen = 0; ring.count = 0;
  std::atomic<bool> stop{false};
  std::atomic<long> stale{0}, reads{0}, collections{0};
  constexpr auto relaxed = std::memory_order_relaxed;
  std::vector<std::thread> threads;
  threads.emplace_back([&] {
    long n = 0;
    while (!stop.load(relaxed)) {
      int zero = 0;
      if (!ring.count.compare_exchange_strong(zero, -1)) continue;  // lwarx/stwcx.
      const int g = ring.gen.load(relaxed) + 1;
      ring.gen.store(g, relaxed);
      std::atomic_thread_fence(std::memory_order_acq_rel);  // the game's lwsync
      ring.first.store(g, relaxed);
      if (fence) std::atomic_thread_fence(std::memory_order_release);  // what codegen emits
      ring.count.store(0, relaxed);
      ++n;
    }
    collections = n;
  });
  for (int i = 0; i < 2; ++i)
    threads.emplace_back([&] {
      long n = 0, bad = 0;
      while (!stop.load(relaxed)) {
        int c = ring.count.load(relaxed);
        if (c < 0 || !ring.count.compare_exchange_strong(c, c + 1)) continue;
        bad += ring.first.load(relaxed) != ring.gen.load(relaxed);
        ++n;
        ring.count.fetch_sub(1);
      }
      reads += n;
      stale += bad;
    });
  threads.emplace_back([&] {
    while (!stop.load(relaxed)) ring.first_free.fetch_add(1);
  });
  std::this_thread::sleep_for(time);
  stop = true;
  for (auto& t : threads) t.join();
  return {collections.load(), reads.load(), stale.load()};
}

}  // namespace

TEST_CASE("Effect list handover: no stale reader with the store-order fence", "[codegen][store-order][litmus]") {
  const Result r = Run(true, std::chrono::milliseconds(3000));
  INFO("collections " << r.collections << ", reads " << r.reads << ", stale " << r.stale);
  REQUIRE(r.collections > 1000);
  CHECK(r.stale == 0);
}

#if defined(__aarch64__) && defined(__APPLE__)
TEST_CASE("Effect list handover: the litmus sees the reorder without the fence", "[codegen][store-order][litmus]") {
  // Proves the check above can fail: on an Apple core the plain pair shows stale readers.
  const Result r = Run(false, std::chrono::milliseconds(3000));
  INFO("collections " << r.collections << ", reads " << r.reads << ", stale " << r.stale);
  CHECK(r.stale > 0);
}
#endif
