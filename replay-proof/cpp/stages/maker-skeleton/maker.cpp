// pair_of, wrap and trio_of, the free functions, not written yet: their
// results are played back, built as the recording says. The rest of the
// Maker written.

#include "maker.h"

#include <Replay.hpp>

int IntPair::sum() const { return a + b; }

long long Trio::total() const { return a + b + c; }

Trio trio_of(long long, long long, long long) { replay_not_implemented(); }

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

long long Maker::trio() const {
  Trio t = trio_of(2, 3, 4);
  return t.total();
}
