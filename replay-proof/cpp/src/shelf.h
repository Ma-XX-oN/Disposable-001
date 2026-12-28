// Shelf: a stack on Slots, whose functions are operators, with a class
// template and a function template besides (stage 3e): identifiers with
// operators and template arguments, after the user's example of 2026-12-28.

#pragma once

/** Slots of ints, read and written by index. */
class Slots {
 public:
  /** @param n Number of slots, at most 8. */
  explicit Slots(int n);
  /** @return The slot at i, to write into. */
  int& operator[](int i);
  /** @return The value at i. */
  int operator[](int i) const;
  /** @return Whether both have as many slots. */
  bool operator==(const Slots& other) const;
  /** @return Whether it has any slots. */
  explicit operator bool() const;

 private:
  int data_[8];
  int n_;
};

/** A value in a box: a class template, defined and instantiated for int in shelf.cpp. */
template <class T>
class Box {
 public:
  explicit Box(T v);
  /** @return The value. */
  T get() const;

 private:
  T v_;
};

/** @return The bigger of a and b: a function template, instantiated for int in shelf.cpp. */
template <class T>
T biggest(T a, T b);

/** A stack on Slots, the API under test. */
class Shelf {
 public:
  /** @param capacity Maximum number of items. */
  explicit Shelf(int capacity);
  /** @param v Item to push. */
  void push(int v);
  /** @return The top item. */
  int peek() const;
  /** @return The removed top item. */
  int pop();
  /** @return Number of items. */
  int size() const;
  /** @return Whether its Slots equal other's. */
  bool same(const Shelf& other) const;
  /** @return Whether its Slots have any slots. */
  bool usable() const;
  /** @return The bigger of ten times its size and 2, through a Box. */
  int boxed() const;

 private:
  Slots slots_;
  int n_;
};
