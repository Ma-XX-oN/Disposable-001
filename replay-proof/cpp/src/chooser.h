// Chooser: an API under test that calls back what it's given (stage 3d-1b),
// a free function or an object with a call operator; and `smallest`, a free
// function under test, which calls the free function `less`.

#pragma once

#include <vector>

/** A comparator, a free function. @return Whether a is less than b. */
bool less(int a, int b);

/** A comparator, an object with a call operator. */
struct Less {
  Less();
  /** @return Whether a is less than b. */
  bool operator()(int a, int b) const;
};

/** Picks the smallest of some values, by a comparator it's given. */
class Chooser {
 public:
  Chooser();
  /** @return The smallest of values by cmp, a function. */
  int choose(const std::vector<int>& values, bool (*cmp)(int, int)) const;
  /** @return The smallest of values by cmp, an object the caller keeps. */
  int choose_by(const std::vector<int>& values, const Less& cmp) const;
  /** @return The smallest of values by cmp, a copy of its own. */
  int choose_value(const std::vector<int>& values, Less cmp) const;
};

/** @return The smallest of values, by less(). */
int smallest(const std::vector<int>& values);
