// Stack with pop() not written yet.

#include "stack.h"

#include <Replay.hpp>

Stack::Stack(int capacity) : a_(capacity) {}

void Stack::push(int v) {
  a_.set(n_, v);
  ++n_;
}

int Stack::pop() { replay_not_implemented(); }
