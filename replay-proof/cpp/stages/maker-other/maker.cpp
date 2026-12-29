// Maker::wrapped() asks another Wrapped for its value than the one wrap()
// returned: the same answer, so only the check of the receiver catches it.

#include "maker.h"

int IntPair::sum() const { return a + b; }

Wrapped::Wrapped(int v) : v(v) {}

Wrapped::Wrapped(const Wrapped& other) : v(other.v) {}

int Wrapped::value() const { return v; }

IntPair pair_of(int a, int b) { return IntPair{a, b}; }

Wrapped wrap(int v) { return Wrapped(v); }

Maker::Maker() = default;

int Maker::paired() const {
  IntPair p = pair_of(1, 2);
  return p.sum();
}

int Maker::wrapped() const {
  Wrapped w = wrap(5);
  Wrapped other(5);
  return other.value();
}
