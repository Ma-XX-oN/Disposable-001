#include "stack.h"

Stack::Stack(int capacity) : a_(capacity) {}

void Stack::push(int v) { pending_[npending_++] = v; }

int Stack::pop() {
  for (int k = 0; k < npending_; ++k) a_.set(n_++, pending_[k]);
  npending_ = 0;
  --n_;
  return a_.get(n_);
}
