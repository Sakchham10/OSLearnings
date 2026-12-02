//
// Created by Sakchham Sangroula on 7/28/26.
//

#ifndef OSLEARNINGS_MLFQ_HPP
#define OSLEARNINGS_MLFQ_HPP

#include "hashMap.hpp"
#include "queue.hpp"
#include "task.hpp"
#include "threadManager.hpp"
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>

enum class runnablePriority {
  First = 0,
  Second = 1,
  Third = 2,
  Fourth = 3,
  Fifth = 4,
  Count = 5
};

class mlfq {
  bool shutDownRequested;
  int numWork;
  std::vector<basics::queue<task>> queues;
  basics::hashMap<std::size_t, std::chrono::milliseconds> queueNumToQuanta;
  std::size_t priorityBoostInterval;
  basics::threadManager<task> manager;
  std::mutex managerAccessLock;
  std::mutex finishedQueueAccessLock;
  std::mutex queuesLock;
  std::condition_variable managerCV;
  std::condition_variable finishedQueueCV;
  basics::hashMap<int, runnablePriority> idToPrevRanPriority;
  void getTaskFromFinishQueue() {
    std::unique_lock<std::mutex> finishWorkAccess(finishedQueueAccessLock);
    while (true) {
      finishedQueueCV.wait(finishWorkAccess, [this]() {
        return manager.getFinishedQueueSize() > 0;
      });
      if (manager.getFinishedQueueSize() > 0) {
        auto newTask = manager.getFinishedWork();
        auto prevPriority =
            static_cast<std::size_t>(idToPrevRanPriority.get(newTask.getId()));
        if (newTask.getUsedFullQuanta()) {
          if (prevPriority < 4) {
            pushTask(std::move(newTask), prevPriority + 1);
          } else {
            pushTask(std::move(newTask), prevPriority);
          }
        } else {
          pushTask(std::move(newTask));
        }
      }
    }
  }
  void managerCallBack() { finishedQueueCV.notify_one(); }

public:
  void pushTask(task newTask, std::size_t priority = 0) {
    std::unique_lock<std::mutex> shutDownLock(managerAccessLock);
    if (shutDownRequested) {
      std::cout << "Shut down has been requested, can't add more tasks\n";
      return;
    }
    numWork++;
    auto timeQuanta = queueNumToQuanta.get(priority);
    newTask.setQuanta(timeQuanta);
    queues[0].append(std::move(newTask));
    shutDownLock.unlock();
    managerCV.notify_all();
  }
  void run() {
    while (true) {
      std::optional<task> nextTask;
      {
        std::unique_lock<std::mutex> shutDownLock(managerAccessLock);
        managerCV.wait(shutDownLock,
                       [this]() { return shutDownRequested || numWork > 0; });
        if (shutDownRequested && numWork == 0) {
          return;
        }
        for (auto i = 0; i < queues.size(); i++) {
          auto &queueAt = queues[i];
          if (queueAt.getSize() > 0) {
            nextTask.emplace(queueAt.popLeft());
            numWork--;
            break;
          }
        }
      }
      if (nextTask.has_value()) {
        manager.submit(std::move(nextTask.value()));
      }
    }
  };
  mlfq(std::size_t priorityBoostMs = 300)
      : shutDownRequested(false), numWork(0),
        queues(static_cast<std::size_t>(runnablePriority::Count)),
        priorityBoostInterval(priorityBoostMs),
        manager([this] { managerCallBack(); }) {
    auto quantum = std::chrono::milliseconds(100);
    for (auto level = static_cast<std::size_t>(runnablePriority::First);
         level < static_cast<std::size_t>(runnablePriority::Count); ++level) {
      queueNumToQuanta.put(level, quantum);
      if (level + 1 < static_cast<std::size_t>(runnablePriority::Count)) {
        quantum *= 2;
      }
    }
  }
  void shutdown() {
    {
      std::unique_lock<std::mutex> shutDownLock(managerAccessLock);
      shutDownRequested = true;
    }
    managerCV.notify_all();
  }
  ~mlfq() {
    shutdown();
    manager.shutdown();
  }
};
#endif // OSLEARNINGS_MLFQ_HPP
