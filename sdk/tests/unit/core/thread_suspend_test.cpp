// A Suspend() from another thread must not park a guest thread inside host code: there it may hold the global
// critical region, and the thread that suspended it would then block on that lock for good (NT only delivers a
// suspend at a safe point). The park waits until the thread is back in game code (GuestCodeScope).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <thread>

#include <rex/thread.h>
#include <rex/thread/mutex.h>

using namespace rex::thread;
using namespace std::chrono_literals;

TEST_CASE("A suspend that lands while the global lock is held parks only after it is released",
          "[thread][suspend]") {
  std::atomic<int> stage{0};  // 1 = holding the lock, 2 = told to let go, 3 = back in game code after the park
  auto thread = Thread::Create({}, [&] {
    GuestCodeScope game(true);
    {
      GuestCodeScope host(false);  // a kernel call
      auto lock = global_critical_region::AcquireDirect();
      stage = 1;
      while (stage.load() != 2) {
      }
    }  // returning to game code: the deferred suspend parks here
    stage = 3;
  });
  REQUIRE(thread);
  while (stage.load() != 1) {
  }
  REQUIRE(thread->Suspend());
  std::this_thread::sleep_for(50ms);  // the signal lands inside the locked region
  stage = 2;

  bool got_lock = false;
  for (auto end = std::chrono::steady_clock::now() + 2s; !got_lock && std::chrono::steady_clock::now() < end;) {
    got_lock = global_critical_region::mutex().try_lock();
    if (got_lock) {
      global_critical_region::mutex().unlock();
    } else {
      std::this_thread::sleep_for(1ms);
    }
  }
  CHECK(got_lock);
  std::this_thread::sleep_for(100ms);
  CHECK(stage.load() == 2);  // parked before running more game code

  REQUIRE(thread->Resume());
  REQUIRE(Wait(thread.get(), false, 5s) == WaitResult::kSuccess);
  CHECK(stage.load() == 3);
}
