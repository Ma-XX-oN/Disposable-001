// Kinds with the comparator within_limit() not written yet.

#include "kinds.h"

#include <Replay.hpp>

#include <cstring>

Kinds::Kinds() = default;

long long Kinds::sum(unsigned char a, short b, unsigned c, long d, unsigned long long e) const {
  return static_cast<long long>(a + b + c + d + e);
}

double Kinds::scale(float f, long double ld) const { return static_cast<double>(f * ld); }

char Kinds::next(char c) const { return static_cast<char>(c + 1); }

char32_t Kinds::wide(char32_t c) const { return c + 1; }

std::size_t Kinds::length(const char* s) const { return std::strlen(s); }

const char* Kinds::label() const { return "kinds"; }

std::string_view Kinds::first(std::string_view s) const { return s.substr(0, s.find(' ')); }

rt::string_view Kinds::tag(rt::string_view s) const { return s; }

int Kinds::total(std::array<int, 3> a) const { return a[0] + a[1] + a[2]; }

std::array<int, 3> Kinds::triple(int v) const { return {v, v, v}; }

std::pair<int, std::string> Kinds::entry(int k) const { return {k, k == 1 ? "one" : "other"}; }

std::tuple<int, double, std::string> Kinds::parts() const { return {1, 2.5, "three"}; }

std::set<int> Kinds::unique(const std::vector<int>& v) const { return {v.begin(), v.end()}; }

std::map<std::string, int> Kinds::counts(const std::vector<std::string>& words) const {
  std::map<std::string, int> out;
  for (const std::string& w : words) ++out[w];
  return out;
}

std::map<int, std::string> Kinds::names() const { return {{1, "one"}, {2, "two"}}; }

std::unordered_map<std::string, int> Kinds::sizes() const { return {{"a", 1}}; }

std::optional<int> Kinds::find(int k) const {
  if (k > 0) return k;
  return std::nullopt;
}

std::size_t Kinds::count(const std::vector<int>& v) const { return v.size(); }

Meters Kinds::lengthen(Meters m) const { return Meters(m.value * 2); }

int Kinds::check(int v) const {
  if (v > 9) throw Overflow{v};
  return v;
}

Opaque Kinds::opaque() const { return Opaque{1}; }

Color Kinds::paint(Color c) const { return c == Color::red ? Color::green : Color::red; }

std::string Kinds::prefix(const char* p, std::size_t n) const { return std::string(p, n); }

int Kinds::small() const { return 3; }

void Kinds::grow(std::vector<int>& values) const { values.push_back(static_cast<int>(values.size()) + 1); }

Meters Kinds::longest(const std::vector<Meters>& lengths) const {
  Meters best = lengths[0];
  for (const Meters& m : lengths)
    if (m.value > best.value) best = m;
  return best;
}

bool Kinds::precise(long double x) const { return x == 1.0000000000000000001L; }

void Kinds::advance(const char*& p) const { p += 2; }

Named Kinds::name_of(const char* text) const { return Named{text}; }

std::size_t Kinds::name_length(const Named& n) const { return n.text.size(); }

std::size_t Kinds::lengths(const std::vector<Named>& names) const {
  std::size_t total = 0;
  for (const Named& n : names) total += n.text.size();
  return total;
}

bool within_limit(int) { replay_not_implemented(); }
