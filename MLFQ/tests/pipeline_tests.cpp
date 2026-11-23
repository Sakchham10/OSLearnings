#include "mlfq.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

using namespace std::chrono_literals;

void check(bool condition, const char *message) {
  if (!condition)
    throw std::runtime_error(message);
}

void test_task_first_slice() {
  task work(2s, 0ms);
  work.setQuanta(100ms);
  auto start = std::chrono::steady_clock::now();
  work();
  auto elapsed = std::chrono::steady_clock::now() - start;
  check(elapsed >= 100ms, "CPU slice returned before its budget");
  check(elapsed < 1500ms, "CPU slice appears to have run the whole burst");
  check(work.cpuTimeCompleted >= 100ms, "CPU progress was not recorded");
  check(work.cpuTimeCompleted < 2s, "CPU burst should still be unfinished");
  check(!work.isIO(), "CPU-only task requested I/O");
}

void test_short_and_finished_bursts() {
  task work(10ms, 0ms);
  work.setQuanta(100ms);
  work.runTask();
  check(work.cpuTimeCompleted >= 10ms, "Short CPU burst did not finish");
  check(work.cpuTimeCompleted < 100ms, "Short burst consumed a full quantum");
  auto completed = work.cpuTimeCompleted;
  work.runTask();
  check(work.cpuTimeCompleted == completed, "Finished task ran CPU work again");
  check(!work.isIO(), "Finished CPU-only task requested I/O");
}

void test_zero_budget_and_io_only() {
  task noBudget(20ms, 0ms);
  noBudget.runTask();
  check(noBudget.cpuTimeCompleted == 0ms, "Zero budget consumed CPU work");
  task ioOnly(0ms, 25ms);
  ioOnly.setQuanta(100ms);
  ioOnly();
  check(ioOnly.cpuTimeCompleted == 0ms, "I/O-only task consumed CPU work");
  check(ioOnly.isIO(), "I/O-only task did not request I/O");
  check(ioOnly.getIO() == 25ms, "I/O-only task lost remaining I/O duration");
}

// Move-only just like task, with an observable result from its worker.
struct observed_task {
  task work{2s, 0ms};
  std::unique_ptr<std::promise<std::thread::id>> result;
  void operator()() {
    work();
    if (work.cpuTimeCompleted < 100ms || work.cpuTimeCompleted >= 2s)
      throw std::runtime_error("Worker did not execute one first slice");
    result->set_value(std::this_thread::get_id());
  }
};

void test_worker_executes_task() {
  auto result = std::make_unique<std::promise<std::thread::id>>();
  auto future = result->get_future();
  observed_task work{task(2s, 0ms), std::move(result)};
  work.work.setQuanta(100ms);
  basics::threadManager<observed_task> manager(1);
  manager.submit(std::move(work));
  check(future.wait_for(3s) == std::future_status::ready,
        "Worker did not return a slice result");
  check(future.get() != std::this_thread::get_id(),
        "Task ran on the submitting thread");
}

void test_pool_drains_every_submission() {
  constexpr int count = 80; // Exceeds the manager's queue capacity of 30.
  std::array<std::atomic<int>, count> calls{};
  using job = std::function<void()>;
  {
    basics::threadManager<job> manager(4);
    for (int i = 0; i < count; ++i)
      manager.submit([&calls, i] { ++calls[i]; });
  } // Destruction must join workers and drain queued jobs.
  for (const auto &call : calls)
    check(call.load() == 1, "Submission was lost or executed more than once");
}

// A thread-local destructor signals actual worker exit, independently of the
// manager destructor (which would otherwise mask a missing shutdown notify).
struct worker_exit_signal {
  std::shared_ptr<std::promise<void>> exited;
  ~worker_exit_signal() {
    if (exited)
      exited->set_value();
  }
};

void test_shutdown_wakes_idle_worker() {
  auto exited = std::make_shared<std::promise<void>>();
  auto exitResult = exited->get_future();
  std::promise<void> initialized;
  auto ready = initialized.get_future();
  basics::threadManager<std::function<void()>> manager(1);
  manager.submit([&initialized, exited] {
    thread_local worker_exit_signal signal{exited};
    initialized.set_value();
  });
  check(ready.wait_for(3s) == std::future_status::ready,
        "Worker did not initialize exit observation");
  // Allow the now-idle worker to reach its condition-variable wait.
  std::this_thread::sleep_for(50ms);
  manager.shutdown();
  check(exitResult.wait_for(3s) == std::future_status::ready,
        "Idle worker did not exit until manager destruction");
  manager.shutdown(); // Repeated requests must also be harmless.
}

void test_shutdown_returns_while_work_is_running_and_drains_queue() {
  std::promise<void> release;
  auto gate = release.get_future().share();
  std::promise<void> started;
  auto running = started.get_future();
  std::array<std::atomic<int>, 6> calls{};
  std::atomic<int> rejectedCalls{0};
  bool returnedBeforeRelease = false;
  bool startedInTime = false;
  {
    basics::threadManager<std::function<void()>> manager(1);
    manager.submit([&] {
      started.set_value();
      gate.wait();
      ++calls[0];
    });
    startedInTime = running.wait_for(3s) == std::future_status::ready;
    for (std::size_t i = 1; i < calls.size(); ++i)
      manager.submit([&, i] { ++calls[i]; });
    auto shutdown = std::async(std::launch::async, [&] { manager.shutdown(); });
    returnedBeforeRelease = shutdown.wait_for(1s) == std::future_status::ready;
    // Release even if shutdown incorrectly waits, so failure cleanup can join.
    release.set_value();
    shutdown.get();
    manager.shutdown();
    manager.submit([&] { ++rejectedCalls; });
  }
  check(startedInTime, "Worker did not start the gated task");
  check(returnedBeforeRelease, "shutdown waited for active work to finish");
  for (const auto &call : calls)
    check(call.load() == 1, "Shutdown lost or repeated accepted work");
  check(rejectedCalls.load() == 0, "Submission after shutdown was executed");
}

void test_shutdown_wakes_blocked_submitter() {
  std::promise<void> release;
  auto gate = release.get_future().share();
  std::promise<void> started;
  auto running = started.get_future();
  std::promise<void> submitting;
  auto submitStarted = submitting.get_future();
  std::atomic<int> acceptedCalls{0};
  std::atomic<int> rejectedCalls{0};
  bool workerStarted = false;
  bool submitterStarted = false;
  bool initiallyBlocked = false;
  bool wokeBeforeRelease = false;
  {
    basics::threadManager<std::function<void()>> manager(1);
    manager.submit([&] {
      started.set_value();
      gate.wait();
      ++acceptedCalls;
    });
    workerStarted = running.wait_for(3s) == std::future_status::ready;
    // Keep the only worker occupied and fill the bounded queue completely.
    for (std::size_t i = 0; i < manager.maxSize; ++i)
      manager.submit([&] { ++acceptedCalls; });
    auto submitter = std::async(std::launch::async, [&] {
      submitting.set_value();
      manager.submit([&] { ++rejectedCalls; });
    });
    submitterStarted = submitStarted.wait_for(3s) == std::future_status::ready;
    initiallyBlocked = submitter.wait_for(50ms) == std::future_status::timeout;
    manager.shutdown();
    wokeBeforeRelease = submitter.wait_for(1s) == std::future_status::ready;
    // No worker can free queue space until this point. Thus the submitter
    // must wake because of shutdown, rather than normal queue consumption.
    release.set_value();
    submitter.get();
  }
  check(workerStarted && submitterStarted, "Test threads did not start");
  check(initiallyBlocked, "Submission did not block on the full queue");
  check(wokeBeforeRelease, "Shutdown did not wake the blocked submitter");
  check(acceptedCalls.load() == 31, "Shutdown failed to drain accepted work");
  check(rejectedCalls.load() == 0, "Blocked submission was accepted after shutdown");
}

void test_mlfq_enqueue_and_dispatch() {
  auto start = std::chrono::steady_clock::now();
  {
    mlfq scheduler;
    scheduler.pushTask(task(2s, 0ms));
    check(scheduler.numWork == 1, "Enqueue did not count the task");
    check(scheduler.queues[0].getSize() == 1, "Task missed priority zero");
    for (std::size_t i = 1; i < scheduler.queues.size(); ++i)
      check(scheduler.queues[i].getSize() == 0, "Task entered a lower queue");

    // Inspect the queued task, then put the same move-only object back.
    auto queued = scheduler.queues[0].popLeft();
    check(queued.quanta == 100ms, "First-priority quantum was not assigned");
    scheduler.queues[0].append(std::move(queued));

    std::jthread dispatcher([&] { scheduler.run(); });
    // There is no public shutdown yet. Request it under the same mutex used
    // by run(); its existing logic must dispatch queued tasks before exiting.
    {
      std::lock_guard guard(scheduler.lock);
      scheduler.shutDownRequested = true;
    }
    scheduler.cv.notify_all();
    dispatcher.join();
    check(scheduler.numWork == 0, "Dispatcher left pending work");
    check(scheduler.queues[0].getSize() == 0, "Dispatcher left task queued");
  } // The owned manager must finish the submitted task before destruction.
  auto elapsed = std::chrono::steady_clock::now() - start;
  check(elapsed >= 100ms, "Pipeline did not execute its first slice");
  check(elapsed < 1500ms, "Pipeline appears to execute the entire CPU burst");
}

void test_mlfq_accepts_work_while_running() {
  mlfq scheduler;
  std::jthread dispatcher([&] { scheduler.run(); });
  scheduler.pushTask(task(10ms, 0ms));
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  bool dispatched = false;
  while (std::chrono::steady_clock::now() < deadline) {
    {
      std::lock_guard guard(scheduler.lock);
      dispatched = scheduler.numWork == 0;
    }
    if (dispatched)
      break;
    std::this_thread::yield();
  }
  // Always stop and join before reporting a failed check.
  {
    std::lock_guard guard(scheduler.lock);
    scheduler.shutDownRequested = true;
  }
  scheduler.cv.notify_all();
  dispatcher.join();
  check(dispatched, "Running dispatcher did not pick up a new submission");
}

int main() {
  const std::pair<const char *, void (*)()> tests[] = {
      {"task first slice", test_task_first_slice},
      {"short and finished bursts", test_short_and_finished_bursts},
      {"zero budget and I/O-only task", test_zero_budget_and_io_only},
      {"worker executes task", test_worker_executes_task},
      {"pool drains every submission", test_pool_drains_every_submission},
      {"shutdown wakes idle worker", test_shutdown_wakes_idle_worker},
      {"shutdown returns and drains", test_shutdown_returns_while_work_is_running_and_drains_queue},
      {"shutdown wakes blocked submitter", test_shutdown_wakes_blocked_submitter},
      {"MLFQ enqueue and dispatch", test_mlfq_enqueue_and_dispatch},
      {"MLFQ accepts work while running", test_mlfq_accepts_work_while_running},
  };
  int failures = 0;
  for (const auto &[name, test] : tests) {
    try {
      test();
      std::cout << "PASS: " << name << '\n';
    } catch (const std::exception &error) {
      ++failures;
      std::cerr << "FAIL: " << name << ": " << error.what() << '\n';
    }
  }
  return failures ? 1 : 0;
}
