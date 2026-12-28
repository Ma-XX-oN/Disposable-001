// Geo: the API below the Plan (stage 3d-1a). Values an ABI returns in
// registers or through memory, an abstract result, and by-value arguments
// whose copies and destructions are counted.

#pragma once

#include <memory>

/** Three doubles, 24 bytes: arm64 returns it in three floating-point registers. */
struct Vec3 {
  double x, y, z;
  /** @return x² + y² + z². */
  double norm2() const;
};

/** Three long longs, 24 bytes: returned through memory on every ABI tested. */
struct Triple {
  long long a, b, c;
  /** @return a + b + c. */
  long long sum() const;
};

/** A shape; abstract, so a played-back one is built as the class `type` names. */
class Shape {
 public:
  virtual ~Shape();
  /** @return How many sides it has. */
  virtual int sides() const = 0;
  /** @return 7. Not virtual, so a recording can name it in `calls`. */
  int id() const;
};

/** A square. */
class Square : public Shape {
 public:
  int sides() const override;
};

/**
 * A by-value argument whose destructor isn't trivial but whose copy is: with
 * MSVC it comes in a register. Counts its destructions.
 */
struct Token {
  long long id;
  ~Token();
  static int destroyed;
};

/** A by-value argument with a copy constructor and a destructor of its own: it comes by address. */
struct Lease {
  explicit Lease(long long v);
  Lease(const Lease& other);
  ~Lease();
  long long id;
  static int copies;
  static int destroyed;
};

/** Gives values and shapes, and takes tokens and leases. */
class Geo {
 public:
  Geo();
  /** @return {1, 2, 3}. */
  Vec3 origin() const;
  /** @return {1, 2, 3}. */
  Triple triple() const;
  /** @return A new Square. */
  std::unique_ptr<Shape> make() const;
  /** @return The Square Geo keeps. */
  Shape& borrow() const;
  /** @return t's id. */
  long long spend(Token t) const;
  /** @return l's id. */
  long long rent(Lease l) const;
  /** spend() under another name, which no recording names, so it's never hooked. */
  long long spend_plain(Token t) const;
  /** rent() under another name, which no recording names, so it's never hooked. */
  long long rent_plain(Lease l) const;

 private:
  Square kept_;
};
