// Stack: the consumer in the Replay proof, built on FixedArray.

#pragma once

#include "fixedarray.h"

/** A stack that stores its items in a FixedArray and keeps its own count. */
class Stack {
public:
  /** @param capacity Maximum number of items. */
  explicit Stack(int capacity);

  /** @param v Item to push. */
  void push(int v);

  /** @return The removed top item. */
  int pop();

  /** @return The top item. */
  int peek() const;

  /** @return Number of items. */
  int size() const;

private:
  FixedArray arr_;
  int n_ = 0;
};
