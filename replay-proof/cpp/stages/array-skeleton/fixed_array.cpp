// Array as RWF-API: define leaves it: the constructor written, the rest not yet.

#include "fixed_array.h"

#include <Replay.hpp>

Array::Array(int n) : n_(n), data_{} {}

void Array::set(int, int) { replay_not_implemented(); }

int Array::get(int) const { replay_not_implemented(); }
