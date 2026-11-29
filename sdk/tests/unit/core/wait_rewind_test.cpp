// SPDX-License-Identifier: 0BSD
// In-process save point rewind of a POSIX wait object: the wait queue goes back to the capture.
#include <catch2/catch_test_macros.hpp>

#include <rex/thread.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;
namespace rt = rex::thread;

TEST_CASE("Rewind restores the wait queue as captured", "[thread][savepoint]") {
  auto ev = rt::Event::CreateAutoResetEvent(false);
  rt::WaitHandleRewindState empty;
  REQUIRE(rt::CaptureWaitHandleRewindState(ev.get(), &empty));
  REQUIRE(empty.waiters == 0);

  // A thread starts waiting after the capture. In a real rewind its stack (and so its queue node) goes back to
  // the capture, where it was not waiting; here it keeps running, which only matters for the clean-up below.
  std::atomic<int> result{-1};
  std::thread waiter([&] { result = int(rt::Wait(ev.get(), false, 10s)); });
  for (int i = 0; i < 2000; ++i) {
    rt::WaitHandleRewindState now;
    rt::CaptureWaitHandleRewindState(ev.get(), &now);
    if (now.waiters == 1) break;
    std::this_thread::sleep_for(1ms);
  }

  rt::RewindWaitHandle(ev.get(), empty);
  rt::WaitHandleRewindState after;
  rt::CaptureWaitHandleRewindState(ev.get(), &after);
  CHECK(after.waiters == 0);
  CHECK(after.blocks == nullptr);

  // Nobody waits at the capture, so a Set stays on the event for the next wait (before the fix the Set went to
  // the node the rewind should have dropped).
  ev->Set();
  CHECK(rt::Wait(ev.get(), false, 0ms) == rt::WaitResult::kSuccess);

  ev->Set();  // clean-up: wake the waiter that the rewind dropped from the queue
  waiter.join();
  CHECK(result != -1);
}

TEST_CASE("Waits time out and wake on Set", "[thread]") {
  auto ev = rt::Event::CreateManualResetEvent(false);
  auto t0 = std::chrono::steady_clock::now();
  REQUIRE(rt::Wait(ev.get(), false, 30ms) == rt::WaitResult::kTimeout);
  REQUIRE(std::chrono::steady_clock::now() - t0 >= 30ms);

  std::atomic<int> woken{0};
  std::thread a([&] { woken += rt::Wait(ev.get(), false, 10s) == rt::WaitResult::kSuccess; });
  std::thread b([&] { woken += rt::Wait(ev.get(), false, 10s) == rt::WaitResult::kSuccess; });
  std::this_thread::sleep_for(20ms);
  t0 = std::chrono::steady_clock::now();
  ev->Set();
  a.join();
  b.join();
  REQUIRE(woken == 2);
  REQUIRE(std::chrono::steady_clock::now() - t0 < 1s);
}
