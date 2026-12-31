// Calc as RWF-API: define leaves it: twice() not written yet, so a recording
// gives its answers; Tally and Worker written.

#include "worker.h"

#include <Replay.hpp>

#include <future>
#include <thread>

Calc::Calc() = default;

int Calc::twice(int) const { replay_not_implemented(); }

Tally::Tally() = default;

void Tally::heard(int value) { sum_ += value; }

int Tally::total() const { return sum_; }

Worker::Worker(const Calc& calc) : calc_(calc) {}

int Worker::twice_on_thread(int x) const {
  int result = 0;
  std::thread t([&] { result = calc_.twice(x); });
  t.join();
  return result;
}

int Worker::twice_async(int x) const {
  return std::async(std::launch::async, [&] { return calc_.twice(x); }).get();
}

void Worker::tell_on_thread(Tally& tally, int value) const {
  std::thread t([&] { tally.heard(value); });
  t.join();
}
