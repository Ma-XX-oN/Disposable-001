// Maker: an API under test on free functions that return classes by value
// (stage 3e). With MSVC a free function returns a small plain aggregate in
// registers, unlike a member function, which returns every class through a
// hidden pointer.

#pragma once

/** Two ints, 8 bytes, a plain aggregate: with MSVC a free function returns it in a register. */
struct IntPair {
  int a, b;
  /** @return a + b. */
  int sum() const;
};

/**
 * An int with a copy constructor of its own, so every ABI tested returns it
 * through a hidden pointer, from a free function too.
 */
struct Wrapped {
  explicit Wrapped(int v);
  Wrapped(const Wrapped& other);
  /** @return The value it was made with. */
  int value() const;
  int v;
};

/**
 * A Wrapped in an aggregate whose own copy assignment and destructor are
 * trivial, though its copy constructor isn't: with MSVC at /Od a free
 * function returns it through a temporary, so no pointer to the caller's
 * object arrives.
 */
struct Boxed {
  Wrapped w;
};

/** Two long longs, 16 bytes: Trio's base. */
struct LongPair {
  long long a, b;
};

/**
 * A LongPair and a third long long, 24 bytes: an aggregate since C++17,
 * which allows it a public base, and not by C++14's rules, which MSVC follows
 * in returning a class. C++'s traits count it with plain aggregates.
 */
struct Trio : LongPair {
  long long c;
  /** @return a + b + c. */
  long long total() const;
};

/** @return {a, b}. */
IntPair pair_of(int a, int b);

/** @return {{a, b}, c}. */
Trio trio_of(long long a, long long b, long long c);

/** @return Wrapped(v). */
Wrapped wrap(int v);

/** @return Boxed{Wrapped(v)}. */
Boxed box_of(int v);

/** @return p.a * 10 + p.b. */
int weigh(const IntPair& p);

/** @return p->a + p->b. */
int weigh_at(const IntPair* p);

/** @return b's value. */
int unbox(Boxed b);

/** @return weigh(p), p taken by value. */
int weigh_copy(IntPair p);

/** Uses what pair_of, wrap and box_of return. */
class Maker {
 public:
  Maker();
  /** @return The sum of pair_of(1, 2). */
  int paired() const;
  /** @return The value of wrap(5). */
  int wrapped() const;
  /** @return weigh() and weigh_at() of pair_of(3, 4), added: the pair's first use is a reference. */
  int weighed() const;
  /** @return unbox() of a copy of box_of(6): the box's first use is the copy's source. */
  int copied() const;
  /** @return weigh_copy() of pair_of(3, 4): the pair's first use is a by-value argument, a copy. */
  int weighed_copy() const;
  /** @return The total of trio_of(2, 3, 4), an aggregate with a base. */
  long long trio() const;
};
