#include "mlfq.hpp"
#include "task.hpp"

int main() {
  {
    mlfq lfq = mlfq();
    auto task1 = task(1);
    auto task2 = task(2);
    auto task3 = task(3);
    lfq.pushTask(std::move(task1));
    lfq.pushTask(std::move(task2));
    lfq.pushTask(std::move(task3));
    std::thread t1(&mlfq::run, &lfq);
    lfq.shutdown();
    t1.join();
  }
}
