// Stack: the API under test, built on an Array.

#pragma once

#include "fixed_array.h"

/** A stack that stores its items in an Array and keeps its own count. */
class Stack {
 public:
  /** @param capacity Maximum number of items. */
  explicit Stack(int capacity);

  /** @param v Item to push. */
  void push(int v);

  /** @return The removed top item. */
  int pop();

 private:
  Array a_;
  int n_ = 0;
};
