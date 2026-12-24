// Array with a bug: get() returns the wrong element.

#include "fixed_array.h"

Array::Array(int n) : n_(n), data_{} {}

void Array::set(int i, int v) { data_[i] = v; }

int Array::get(int i) const { return data_[i] + 1; }
