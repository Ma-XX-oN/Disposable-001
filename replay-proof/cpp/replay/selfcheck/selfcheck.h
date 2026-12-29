// Replay's self-check (REPLAY.md "C++ objects and constructors", Calibration):
// classes whose calls calibration's last step records a run of, in the
// implementation view, with the facts just measured, before any recording of
// the user's runs on this toolchain (selfcheck.jsonl). Each record checks one
// thing Replay does with what it measured or looks up: names with operators,
// a class template and a const member; a `new`, a `new[]` keeping a count, a
// default-initialised `new[]` and a plain construction told apart; a result
// by value bound to the caller's object, from a member and a free function; a
// hooked call within one file; and a function not written yet, taking by
// value a class with a destructor, played back.

#pragma once

#include <Replay.hpp>

namespace replay_selfcheck {

/** Slots read and written by index: operators in identifiers. */
class Slots {
 public:
  explicit Slots(int n);
  int& operator[](int i);
  int operator[](int i) const;

 private:
  int data_[4];
  int n_;
};

/** A class template, instantiated for int in selfcheck.cpp. */
template <class T>
class Box {
 public:
  explicit Box(T v);
  T get() const;

 private:
  T v_;
};

/** Made by a `new`, a `new[]`, a default-initialised `new[]` and a plain construction. */
class Item {
 public:
  Item();
  explicit Item(int v);
  ~Item();  // so that a new[] of them keeps a count before the elements
  int value() const;

 private:
  int v_;
};

/** Returned by value through a hidden pointer on every ABI: its copy constructor isn't trivial. */
class Ticket {
 public:
  explicit Ticket(int n);
  Ticket(const Ticket& other);
  int number() const;

 private:
  int n_;
  int pad_[5];
};

/** Hands out Tickets: a member function returning one by value. */
class Office {
 public:
  Office();
  Ticket issue(int n) const;
};

/** A free function returning a Ticket by value. */
Ticket issue_free(int n);

/** Passed by value: its destructor isn't trivial; with MSVC it comes in a register, elsewhere by address. */
class Token {
 public:
  /** @param counted Whether its destruction counts: not for the values the recording makes to compare with. */
  explicit Token(int v, bool counted = true);
  ~Token();
  bool operator==(const Token& other) const;
  int v;
  bool counted;
};

/** How many counted Tokens have been destroyed. */
int destroyed_tokens();

/** Not written yet: the self-check plays its call back. */
int unwritten(Token t);

/** The API the self-check's recording calls: each function makes the calls it lists. */
class Checker {
 public:
  explicit Checker(const Office& office);
  /** Writes v into slot 0: Slots::operator[](int), called within this file. */
  void fill(int v);
  /** @return Slot 0: Slots::operator[](int) const. */
  int peek() const;
  /** @return v through a Box<int>. */
  int boxed(int v) const;
  /** @return The sum of Items made by a new, a new[], a default-initialised new[] and a plain construction. */
  int made() const;
  /** @return The number of a Ticket the Office issues into a local. */
  int ticket(int n) const;
  /** @return The number of a Ticket issue_free makes into a local. */
  int ticket_free(int n) const;
  /** @return What unwritten() answers for a Token of v. */
  int spend(int v) const;

 private:
  Slots slots_;
  const Office& office_;
};

}  // namespace replay_selfcheck
