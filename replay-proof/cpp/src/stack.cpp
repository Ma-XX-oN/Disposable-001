#include "stack.h"

Stack::Stack(int capacity) : a_(capacity) {}

void Stack::push(int v) {
  a_.set(n_, v);
  ++n_;
}

int Stack::pop() {
  --n_;
  return a_.get(n_);
}
