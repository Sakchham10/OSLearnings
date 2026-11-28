#ifndef BASICS_THREADMANAGER_HPP
#define BASICS_THREADMANAGER_HPP
#include "queue.hpp"
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <iostream>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace basics {

template <typename T> class threadManager {
  bool shuttingDown;
  std::vector<std::thread> threads;
  int threadCount;
  queue<T> workQueue;
  queue<T> finishQueue;
  std::mutex workQueueLock;
  std::condition_variable cv;
  std::size_t maxSize;
  std::function<void()> finishQueueCallBack;
  void notifyFinishedWork() {}
  void threadTask() {
    std::optional<T> work;
    while (true) {
      {
        std::unique_lock<std::mutex> queueAccessLock(workQueueLock);
        cv.wait(queueAccessLock,
                [this]() { return shuttingDown || workQueue.getSize() > 0; });
        if (shuttingDown && workQueue.getSize() == 0) {
          return;
        }
        work.emplace(workQueue.popLeft());
      }
      cv.notify_all();
      try {
        (*work)();
        finishQueue.append(work);
        finishQueueCallBack();
      } catch (...) {
        std::cout << "Could not perform an operation.\n";
      }
    }
  }; // namespace basics

public:
  ~threadManager() {
    {
      std::unique_lock<std::mutex> queueAccessLock(workQueueLock);
      shuttingDown = true;
    }
    cv.notify_all();
    for (auto &thread : threads) {
      thread.join();
    };
  };
  threadManager(int count = 10)
      : shuttingDown(false), threads(std::vector<std::thread>()),
        threadCount(count), workQueue(queue<T>()), maxSize(30) {
    threads.reserve(threadCount);
    for (auto i = 0; i < threadCount; i++) {
      threads.emplace_back(&threadManager::threadTask, this);
    }
  }
  void submit(T task) {
    std::unique_lock<std::mutex> queueAcessLock(workQueueLock);
    cv.wait(queueAcessLock,
            [this]() { return shuttingDown || workQueue.getSize() < maxSize; });
    if (shuttingDown) {
      std::cout << "Shut down has been requested, can't add more tasks\n";
      return;
    }
    workQueue.append(std::move(task));
    queueAcessLock.unlock();
    cv.notify_one();
  }
  void shutdown() {
    {
      std::unique_lock<std::mutex> queueAcessLock(workQueueLock);
      shuttingDown = true;
    }
    cv.notify_all();
  }
  T getFinishedWork() {
    if (finishQueue.getSize() >= 1) {
      return finishQueue.popLeft();
    }
  }
  int getFinishedQueueSize() { return finishQueue.getSize(); }
};

} // namespace basics

#endif
