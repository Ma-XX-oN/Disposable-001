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

/** @return {a, b}. */
IntPair pair_of(int a, int b);

/** @return Wrapped(v). */
Wrapped wrap(int v);

/** Uses what pair_of and wrap return. */
class Maker {
 public:
  Maker();
  /** @return The sum of pair_of(1, 2). */
  int paired() const;
  /** @return The value of wrap(5). */
  int wrapped() const;
};
