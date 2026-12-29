// pair_of and wrap, the free functions, not written yet: their results are
// played back, built as the recording says. The rest of the Maker written.

#include "maker.h"

#include <Replay.hpp>

int IntPair::sum() const { return a + b; }

Wrapped::Wrapped(int v) : v(v) {}

Wrapped::Wrapped(const Wrapped& other) : v(other.v) {}

int Wrapped::value() const { return v; }

IntPair pair_of(int, int) { replay_not_implemented(); }

Wrapped wrap(int) { replay_not_implemented(); }

Maker::Maker() = default;

int Maker::paired() const {
  IntPair p = pair_of(1, 2);
  return p.sum();
}

int Maker::wrapped() const {
  Wrapped w = wrap(5);
  return w.value();
}
