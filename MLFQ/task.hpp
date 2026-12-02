//
// Created by Sakchham Sangroula on 7/30/26.
//

#ifndef OSLEARNINGS_TASK_HPP
#define OSLEARNINGS_TASK_HPP
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <random>
#include <syncstream>

class task {
  int id;
  std::chrono::milliseconds cpuTime;
  std::chrono::milliseconds ioTime;
  std::chrono::milliseconds cpuTimeCompleted;
  std::chrono::milliseconds ioTimeCompleted;
  std::chrono::milliseconds nextIoDuration;
  std::chrono::milliseconds quanta;
  bool shouldRunIO;
  bool usedFullQuanta;

  int getWork() {
    // don't want to make this static becuase of data races between threads.
    thread_local std::random_device rd;
    thread_local std::mt19937 gen(rd());
    double cpuRemaining = std::max(
        0.0, static_cast<double>((cpuTime - cpuTimeCompleted).count()));
    double ioRemaining =
        std::max(0.0, static_cast<double>((ioTime - ioTimeCompleted).count()));
    double totalRemaining = (cpuRemaining + ioRemaining);
    if (totalRemaining <= 0.0) {
      return 0;
    }
    double ioProbability = ioRemaining / totalRemaining;
    std::bernoulli_distribution dist(ioProbability);
    return dist(gen) ? 1 : 0;
  }
  void calculateNextIoDuration() {
    if (ioTimeCompleted >= ioTime) {
      nextIoDuration = static_cast<std::chrono::milliseconds>(0);
      return;
    }
    if (cpuTimeCompleted >= cpuTime) {
      nextIoDuration = (ioTime - ioTimeCompleted);
      return;
    }
    static std::random_device rd;
    static std::mt19937 gen(rd());
    std::uniform_int_distribution<std::size_t> dist(
        0, (ioTime - ioTimeCompleted).count());
    nextIoDuration = std::chrono::milliseconds(dist(gen));
  }

public:
  // TODO: make move constructor, see mlfq.hpp (std::move(task))
  void operator()() { runTask(); }
  void runTask() {
    shouldRunIO = false;
    auto budget = std::min(quanta, cpuTime - cpuTimeCompleted);
    if (budget <= std::chrono::milliseconds::zero()) {
      auto work = getWork();
      if (work == 1) {
        shouldRunIO = true;
        calculateNextIoDuration();
      }
      return;
    }
    if (quanta >= cpuTime - cpuTimeCompleted) {
      usedFullQuanta = false;
    } else {
      usedFullQuanta = true;
    }
    auto start = std::chrono::steady_clock::now();
    auto end = start;
    // TODO: We are checking wall time instead of actual cpu elapsed time. Maybe
    // do some dummy work and check timing that way.
    while (end - start < budget) {
      end = std::chrono::steady_clock::now();
    }
    std::osyncstream(std::cout)
        << "Ran task with id: " << id << " for " << budget.count()
        << " milliseconds." << std::endl;
    cpuTimeCompleted +=
        std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    auto work = getWork();
    if (work == 1) {
      shouldRunIO = true;
      calculateNextIoDuration();
    }
  }
  int getId() { return id; }
  std::chrono::milliseconds getIO() { return nextIoDuration; }
  void setQuanta(std::chrono::milliseconds quanta) { this->quanta = quanta; };
  bool isIO() { return shouldRunIO; };
  bool getUsedFullQuanta() { return usedFullQuanta; }
  ~task() = default;
  task(task &&) = default;
  task(int id, std::chrono::milliseconds cpu = std::chrono::milliseconds(10),
       std::chrono::milliseconds io = std::chrono::milliseconds(10))
      : id(id), cpuTime(cpu), ioTime(io), cpuTimeCompleted(0),
        ioTimeCompleted(0), nextIoDuration(0),
        quanta(std::chrono::milliseconds(0)), shouldRunIO(false) {}
};

#endif // OSLEARNINGS_TASK_HPP
