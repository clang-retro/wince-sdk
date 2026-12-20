// Checks the thread support of the C++ library: threads, mutexes,
// condition variables, futures, atomics, latches, barriers, stop tokens,
// call_once and thread_local variables.
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <latch>
#include <mutex>
#include <shared_mutex>
#include <stop_token>
#include <thread>
#include <vector>

static int failures;

/// Records a failed check.
static void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::printf("FAIL: %s\n", what);
  }
}

thread_local int tls_value = 1;

/// Runs the checks and prints a summary.
int main() {
  using namespace std::chrono_literals;

  // Threads and a mutex.
  std::mutex m;
  int sum = 0;
  std::vector<std::thread> ts;
  for (int k = 1; k <= 8; ++k)
    ts.emplace_back([&, k] {
      std::lock_guard g(m);
      sum += k;
    });
  for (auto &t : ts)
    t.join();
  check(sum == 36, "threads and mutex");

  // thread_local: each thread has its own copy.
  tls_value = 5;
  int seen = 0;
  std::thread([&] {
    seen = tls_value;
    tls_value = 9;
  }).join();
  check(seen == 1 && tls_value == 5, "thread_local");

  // A condition variable: a producer and a consumer.
  std::condition_variable cv;
  std::vector<int> queue;
  bool done = false;
  std::thread consumer([&] {
    std::unique_lock lk(m);
    int got = 0;
    while (true) {
      cv.wait(lk, [&] { return !queue.empty() || done; });
      while (!queue.empty()) {
        got += queue.back();
        queue.pop_back();
      }
      if (done)
        break;
    }
    sum = got;
  });
  for (int i = 1; i <= 10; ++i) {
    {
      std::lock_guard g(m);
      queue.push_back(i);
    }
    cv.notify_one();
  }
  {
    std::lock_guard g(m);
    done = true;
  }
  cv.notify_one();
  consumer.join();
  check(sum == 55, "condition_variable");

  // wait_for with a time limit.
  {
    std::unique_lock lk(m);
    auto t0 = std::chrono::steady_clock::now();
    bool r = cv.wait_for(lk, 20ms, [] { return false; });
    check(!r && std::chrono::steady_clock::now() - t0 >= 20ms,
          "wait_for timeout");
  }

  // Futures and async.
  auto f = std::async(std::launch::async, [] { return 6 * 7; });
  check(f.get() == 42, "async");
  std::promise<int> p;
  auto pf = p.get_future();
  std::thread([&] { p.set_value(7); }).join();
  check(pf.get() == 7, "promise");
  auto fe = std::async(std::launch::async, []() -> int { throw 3; });
  try {
    (void)fe.get();
    check(false, "async exception");
  } catch (int e) {
    check(e == 3, "async exception");
  }

  // Atomics and atomic wait.
  std::atomic<int> a{0};
  std::thread waker([&] {
    std::this_thread::sleep_for(5ms);
    a.store(1);
    a.notify_one();
  });
  a.wait(0);
  waker.join();
  check(a.load() == 1, "atomic wait");

  // A latch and a barrier.
  std::latch l(3);
  std::atomic<int> phases{0};
  std::barrier b(3, [&]() noexcept { phases++; });
  std::vector<std::thread> group;
  for (int i = 0; i < 3; ++i)
    group.emplace_back([&] {
      l.count_down();
      l.wait();
      b.arrive_and_wait();
      b.arrive_and_wait();
    });
  for (auto &t : group)
    t.join();
  check(phases.load() == 2, "latch and barrier");

  // jthread and a stop token.
  std::atomic<int> loops{0};
  {
    std::jthread jt([&](std::stop_token st) {
      while (!st.stop_requested()) {
        loops++;
        std::this_thread::yield();
      }
    });
    std::this_thread::sleep_for(2ms);
  }
  check(loops.load() > 0, "jthread");

  // call_once and shared_mutex.
  std::once_flag once;
  int calls = 0;
  std::shared_mutex sm;
  std::vector<std::thread> readers;
  for (int i = 0; i < 4; ++i)
    readers.emplace_back([&] {
      std::call_once(once, [&] { ++calls; });
      std::shared_lock rl(sm);
    });
  for (auto &t : readers)
    t.join();
  {
    std::unique_lock wl(sm);
  }
  check(calls == 1, "call_once");
  check(std::thread::hardware_concurrency() >= 1, "hardware_concurrency");

  std::printf("threads: %s (%d failures)\n", failures ? "FAILED" : "ALL PASSED",
              failures);
  return failures != 0;
}
