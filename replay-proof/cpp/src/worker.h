// Worker: an API under test that calls its dependency, and a callback it's
// given, on threads it starts and waits for (stage 3g): REPLAY.md's
// deterministic case of concurrent code.

#pragma once

/** A dependency: doubles a number. */
class Calc {
 public:
  Calc();
  /** @return 2 * x. */
  int twice(int x) const;
};

/** A callback object: keeps the sum of what it hears. */
class Tally {
 public:
  Tally();
  /** Adds value to the sum. */
  void heard(int value);
  /** @return The sum of the values heard. */
  int total() const;

 private:
  int sum_ = 0;
};

/** Calls a Calc, or a Tally it's given, on a thread it starts, and waits for it. */
class Worker {
 public:
  explicit Worker(const Calc& calc);
  /** @return calc.twice(x), called on a std::thread this joins. */
  int twice_on_thread(int x) const;
  /** @return calc.twice(x), called by std::async on a thread of its own, its future waited for. */
  int twice_async(int x) const;
  /** Calls tally.heard(value) on a std::thread this joins. */
  void tell_on_thread(Tally& tally, int value) const;

 private:
  const Calc& calc_;
};
