// Stack that also builds a scratch Array it doesn't keep.

#include "stack.h"

Stack::Stack(int capacity) : a_(capacity) {
  Array scratch(capacity);
  (void)scratch;
}

void Stack::push(int v) {
  a_.set(n_, v);
  ++n_;
}

int Stack::pop() {
  --n_;
  return a_.get(n_);
}
