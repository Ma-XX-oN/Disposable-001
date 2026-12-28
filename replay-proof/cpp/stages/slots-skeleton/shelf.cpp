// Slots' operators and the templates' functions not written yet, their
// constructors written, as a skeleton writes them; Shelf written.

#include "shelf.h"

#include <Replay.hpp>

Slots::Slots(int n) : data_{}, n_(n) {}

int& Slots::operator[](int) { replay_not_implemented(); }

int Slots::operator[](int) const { replay_not_implemented(); }

bool Slots::operator==(const Slots&) const { replay_not_implemented(); }

Slots::operator bool() const { replay_not_implemented(); }

template <class T>
Box<T>::Box(T v) : v_(v) {}

template <class T>
T Box<T>::get() const {
  replay_not_implemented();
}

template <class T>
T biggest(T, T) {
  replay_not_implemented();
}

template class Box<int>;
template int biggest<int>(int, int);

Shelf::Shelf(int capacity) : slots_(capacity), n_(0) {}

void Shelf::push(int v) {
  slots_[n_] = v;
  ++n_;
}

int Shelf::peek() const {
  const Slots& s = slots_;
  return s[n_ - 1];
}

int Shelf::pop() {
  --n_;
  return slots_[n_];
}

int Shelf::size() const { return n_; }

bool Shelf::same(const Shelf& other) const { return slots_ == other.slots_; }

bool Shelf::usable() const { return static_cast<bool>(slots_); }

int Shelf::boxed() const {
  Box<int> b(n_ * 10);
  return biggest<int>(b.get(), 2);
}
