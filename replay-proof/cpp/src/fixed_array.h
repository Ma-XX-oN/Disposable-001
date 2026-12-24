// Array: a fixed-size array of ints, the API below the Stack.

#pragma once

/** A fixed-size array of ints (at most 16). */
class Array {
 public:
  /** @param n Number of elements. */
  explicit Array(int n);

  /** @param i Index. @param v Value. */
  void set(int i, int v);

  /** @param i Index. @return The element. */
  int get(int i) const;

 private:
  int n_;
  int data_[16];
};
