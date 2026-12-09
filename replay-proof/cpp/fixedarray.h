// FixedArray: the provider (dependency) in the Replay proof.
//
// Everything is defined in the header, the case where a compiler would normally
// inline the calls.  The class holds no Replay code.

#pragma once

#include <array>

/** A fixed-size array of ints (capacity 64). */
class FixedArray {
public:
  /** @param n Number of elements in use. */
  explicit FixedArray(int n) : n_(n) { data_.fill(0); }

  /** @param i Index. @param v Value. */
  void set(int i, int v) { data_[i] = v; }

  /** @param i Index. @return The element. */
  int get(int i) const { return data_[i]; }

private:
  std::array<int, 64> data_;
  int n_;
};
