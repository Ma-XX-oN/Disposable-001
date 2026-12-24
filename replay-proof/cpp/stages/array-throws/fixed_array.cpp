// Array whose get() throws an exception no recording expects.

#include "fixed_array.h"

#include <stdexcept>

Array::Array(int n) : n_(n), data_{} {}

void Array::set(int i, int v) { data_[i] = v; }

int Array::get(int) const { throw std::out_of_range("index out of range"); }
