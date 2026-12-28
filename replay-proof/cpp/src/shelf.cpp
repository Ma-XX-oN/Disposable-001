#include "shelf.h"

Slots::Slots(int n) : data_{}, n_(n) {}

int& Slots::operator[](int i) { return data_[i]; }

int Slots::operator[](int i) const { return data_[i]; }

bool Slots::operator==(const Slots& other) const { return n_ == other.n_; }

Slots::operator bool() const { return n_ > 0; }

template <class T>
Box<T>::Box(T v) : v_(v) {}

template <class T>
T Box<T>::get() const {
  return v_;
}

template <class T>
T biggest(T a, T b) {
  return a < b ? b : a;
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
