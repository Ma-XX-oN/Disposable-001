// Kinds: values of many kinds, the API below the Recorder (stage 3c). A
// recording writes each as JSON, and Replay makes it as the program would.

#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "rt/string_view.h"

/** A length, made only explicitly: a recording writes it with "type". */
struct Meters {
  explicit Meters(double v) : value(v) {}
  double value;
  bool operator==(const Meters& other) const { return value == other.value; }
};

/**
 * A name: a class holding a std::string, so not trivially copyable, and not a
 * type Replay writes as JSON, so Replay keeps no copy of one.
 */
struct Named {
  std::string text;
  bool operator==(const Named& other) const { return text == other.text; }
};

/** Thrown for a value over 9; not a std::exception. */
struct Overflow {
  int code;
};

/** A value with no operator==, so a recording can't check one. */
struct Opaque {
  int v;
};

/** Colours: a recording writes one by its name, {"symbol": "Color::red"}. */
enum class Color { red, green };

/** A comparator a recording can name in a `compare`: whether value is under 10. */
bool within_limit(int value);

/** Values of many kinds. */
class Kinds {
 public:
  Kinds();

  /** @return The sum of one of each integer type. */
  long long sum(unsigned char a, short b, unsigned c, long d, unsigned long long e) const;
  /** @return f times ld. */
  double scale(float f, long double ld) const;
  /** @return The character after c. */
  char next(char c) const;
  /** @return The code point after c. */
  char32_t wide(char32_t c) const;
  /** @return The length of a C string. */
  std::size_t length(const char* s) const;
  /** @return "kinds", a string literal. */
  const char* label() const;
  /** @return s up to its first space. */
  std::string_view first(std::string_view s) const;
  /** @return s itself. */
  rt::string_view tag(rt::string_view s) const;
  /** @return The sum of the three. */
  int total(std::array<int, 3> a) const;
  /** @return v three times. */
  std::array<int, 3> triple(int v) const;
  /** @return k and its name. */
  std::pair<int, std::string> entry(int k) const;
  /** @return 1, 2.5 and "three". */
  std::tuple<int, double, std::string> parts() const;
  /** @return The distinct values. */
  std::set<int> unique(const std::vector<int>& v) const;
  /** @return How often each word occurs. */
  std::map<std::string, int> counts(const std::vector<std::string>& words) const;
  /** @return 1 and 2, with their names. */
  std::map<int, std::string> names() const;
  /** @return "a" and its length. */
  std::unordered_map<std::string, int> sizes() const;
  /** @return k when it's positive, otherwise nothing. */
  std::optional<int> find(int k) const;
  /** @return How many values. */
  std::size_t count(const std::vector<int>& v) const;
  /** @return Twice m. */
  Meters lengthen(Meters m) const;
  /** @return v; throws Overflow{v} when v is over 9. */
  int check(int v) const;
  /** @return An Opaque. */
  Opaque opaque() const;
  /** @return The colour after c. */
  Color paint(Color c) const;
  /** @return The first n characters at p, which needn't be NUL-terminated. */
  std::string prefix(const char* p, std::size_t n) const;
  /** @return 3, a value a recording may check against a bound. */
  int small() const;
  /** Appends to values the number after its size: {1, 2} becomes {1, 2, 3}. */
  void grow(std::vector<int>& values) const;
  /** @return The longest of lengths. */
  Meters longest(const std::vector<Meters>& lengths) const;
  /** @return Whether x is 1.0000000000000000001, which a long double holds and a double doesn't. */
  bool precise(long double x) const;
  /** Moves p past its first two characters: "abc" becomes "c". */
  void advance(const char*& p) const;
  /** @return A Named holding text. */
  Named name_of(const char* text) const;
  /** @return The length of n's text. */
  std::size_t name_length(const Named& n) const;
  /** @return The total length of the names' texts. */
  std::size_t lengths(const std::vector<Named>& names) const;
};
