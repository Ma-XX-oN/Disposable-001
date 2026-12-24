// Stack that buffers pushes and writes them to its Array only on pop: correct
// as a stack, so it passes the surface view, but its calls into the Array come
// in a different order from the contract's `calls`.

#pragma once

#include "fixed_array.h"

/** A stack that stores its items in an Array and keeps its own count. */
class Stack {
 public:
  explicit Stack(int capacity);
  void push(int v);
  int pop();

 private:
  Array a_;
  int n_ = 0;
  int pending_[16] = {};
  int npending_ = 0;
};
