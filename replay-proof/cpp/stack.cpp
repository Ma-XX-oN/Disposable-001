// Stack: the consumer in the Replay proof, built on FixedArray.

#include "stack.h"

Stack::Stack(int capacity) : arr_(capacity) {}

void Stack::push(int v) {
  arr_.set(n_, v);  // PUSH-SET
  ++n_;
}

int Stack::pop() {
  --n_;
  return arr_.get(n_);
}

int Stack::peek() const { return arr_.get(n_ - 1); }

int Stack::size() const { return n_; }
