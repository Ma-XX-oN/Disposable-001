#include "maker.h"

int IntPair::sum() const { return a + b; }

Wrapped::Wrapped(int v) : v(v) {}

Wrapped::Wrapped(const Wrapped& other) : v(other.v) {}

int Wrapped::value() const { return v; }

long long Trio::total() const { return a + b + c; }

IntPair pair_of(int a, int b) { return IntPair{a, b}; }

Trio trio_of(long long a, long long b, long long c) { return Trio{{a, b}, c}; }

Wrapped wrap(int v) { return Wrapped(v); }

Boxed box_of(int v) { return Boxed{Wrapped(v)}; }

int weigh(const IntPair& p) { return p.a * 10 + p.b; }

int weigh_at(const IntPair* p) { return p->a + p->b; }

int unbox(Boxed b) { return b.w.value(); }

int weigh_copy(IntPair p) { return weigh(p); }

Maker::Maker() = default;

int Maker::paired() const {
  IntPair p = pair_of(1, 2);
  return p.sum();
}

int Maker::wrapped() const {
  Wrapped w = wrap(5);
  return w.value();
}

int Maker::weighed() const {
  IntPair p = pair_of(3, 4);
  return weigh(p) + weigh_at(&p);
}

int Maker::copied() const {
  Boxed b = box_of(6);
  return unbox(b);
}

int Maker::weighed_copy() const {
  IntPair p = pair_of(3, 4);
  return weigh_copy(p);
}

long long Maker::trio() const {
  Trio t = trio_of(2, 3, 4);
  return t.total();
}
