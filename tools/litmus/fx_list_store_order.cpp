// Litmus test of BO2's effect list protocol (collector sub_822F4650 against readers sub_822E6B78 + sub_822EAD08) on
// the CPU it runs on. No game needed: clang++ -O2 -std=c++20 -o fx_list fx_list_store_order.cpp && ./fx_list MODE [seconds]
// Collector: count 0 -> -1 (compare-and-swap), work, barrier (the game's lwsync), first = gen (plain store),
// count = 0 (plain store). Reader: waits for count >= 0, count + 1 (compare-and-swap), reads first: holding the count
// it must equal gen. It prints how many readers saw the old first.
//   MODE 0  as the game does it          M-series: about 1 reader in 230 collections sees the old first
//   MODE 1  a barrier between the two plain stores (what the game's code lacks): none
//   MODE 2  the port's fix (games/bo2/src/bo2zm_native_entities.cpp: readers wait for threads inside the collector): none
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
struct alignas(64) Ring {
  std::atomic<int> pad0[6];
  std::atomic<int> first;       // +24, like the list's first active index
  std::atomic<int> pad1;        // +28
  std::atomic<int> first_free;  // +32, same cache line: creators add to it
  char gap[2096 - 36];
  std::atomic<int> count;       // +2096
  char gap2[60];
  std::atomic<int> gen;         // what the collector finished, written before its barrier
};
Ring ring;
std::atomic<bool> stop{false};
std::atomic<long> stale{0}, reads{0}, collections{0};
std::atomic<int> collectors{0};  // mode 2: the port's fix, a count of threads inside the collector
int main(int argc, char** argv) {
  const int mode = argc > 1 ? atoi(argv[1]) : 0;
  const bool fix = mode == 1;
  const int seconds = argc > 2 ? atoi(argv[2]) : 10;
  constexpr auto relaxed = std::memory_order_relaxed;
  std::vector<std::thread> threads;
  threads.emplace_back([&] {  // collector
    long n = 0;
    while (!stop.load(relaxed)) {
      int zero = 0;
      if (mode == 2) collectors.fetch_add(1);
      if (!ring.count.compare_exchange_strong(zero, -1)) {
        if (mode == 2) collectors.fetch_sub(1);
        continue;
      }
      const int g = ring.gen.load(relaxed) + 1;
      ring.gen.store(g, relaxed);
      std::atomic_thread_fence(std::memory_order_acq_rel);  // the game's lwsync
      ring.first.store(g, relaxed);
      if (fix) std::atomic_thread_fence(std::memory_order_acq_rel);
      ring.count.store(0, relaxed);
      if (mode == 2) collectors.fetch_sub(1);
      ++n;
    }
    collections = n;
  });
  for (int i = 0; i < 2; ++i)
    threads.emplace_back([&] {  // readers
      long n = 0, bad = 0;
      while (!stop.load(relaxed)) {
        int c = ring.count.load(relaxed);
        if (c < 0 || !ring.count.compare_exchange_strong(c, c + 1)) continue;
        if (mode == 2)
          while (collectors.load() != 0) {}
        const int first = ring.first.load(relaxed);
        const int gen = ring.gen.load(relaxed);
        bad += first != gen;
        ++n;
        ring.count.fetch_sub(1);
      }
      reads += n;
      stale += bad;
    });
  threads.emplace_back([&] {  // a creator claiming slots: takes the first index's cache line away
    while (!stop.load(relaxed)) ring.first_free.fetch_add(1);
  });
  std::this_thread::sleep_for(std::chrono::seconds(seconds));
  stop = true;
  for (auto& t : threads) t.join();
  printf("mode %d: %ld collections, %ld reads under the count, %ld saw a stale first\n", mode, collections.load(),
         reads.load(), stale.load());
}
