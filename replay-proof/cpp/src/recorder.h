// Recorder: an API under test that passes Kinds values of every kind and
// returns what it gets back (stage 3c), so that the implementation view
// checks each argument and plays each result back.

#pragma once

#include "kinds.h"

/** Asks a Kinds for one value of each kind. */
class Recorder {
 public:
  /** @param kinds The Kinds it asks. */
  explicit Recorder(const Kinds& kinds);

  long long sum() const;
  double scale() const;
  char next() const;
  char32_t wide() const;
  std::size_t length() const;
  const char* label() const;
  std::string_view first() const;
  rt::string_view tag() const;
  int total() const;
  std::array<int, 3> triple() const;
  std::pair<int, std::string> entry() const;
  std::tuple<int, double, std::string> parts() const;
  std::set<int> unique() const;
  std::map<std::string, int> counts() const;
  std::map<int, std::string> names() const;
  std::unordered_map<std::string, int> sizes() const;
  std::optional<int> find() const;
  std::optional<int> miss() const;
  std::size_t count() const;
  Meters lengthen() const;
  Color paint() const;
  /** @return The first 3 of 4 characters with no NUL after them. */
  std::string prefix() const;
  /** @return {1, 2} after Kinds::grow has appended to it. */
  std::vector<int> grown() const;
  /** @return Kinds::check(12), or minus the code of the Overflow it throws. */
  int guarded() const;
  /** @return Kinds::small(), a value its recording may check against a bound. */
  int small() const;
  /** @return What is left of "abc", in a buffer of its own, after Kinds::advance. */
  std::string advanced() const;

 private:
  const Kinds& kinds_;
};
