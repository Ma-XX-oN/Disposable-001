// Recorder with a bug: tag() passes another string.

#include "recorder.h"

Recorder::Recorder(const Kinds& kinds) : kinds_(kinds) {}

long long Recorder::sum() const { return kinds_.sum(1, 2, 3, 4, 5); }

double Recorder::scale() const { return kinds_.scale(1.5f, 2.0L); }

char Recorder::next() const { return kinds_.next('a'); }

char32_t Recorder::wide() const { return kinds_.wide(U'\u00E9'); }  // U+00E9, e with an acute accent

std::size_t Recorder::length() const { return kinds_.length("hello"); }

const char* Recorder::label() const { return kinds_.label(); }

std::string_view Recorder::first() const { return kinds_.first("two words"); }

rt::string_view Recorder::tag() const { return kinds_.tag("stopped"); }  // wrong: the recording says "started"

int Recorder::total() const { return kinds_.total({1, 2, 3}); }

std::array<int, 3> Recorder::triple() const { return kinds_.triple(2); }

std::pair<int, std::string> Recorder::entry() const { return kinds_.entry(1); }

std::tuple<int, double, std::string> Recorder::parts() const { return kinds_.parts(); }

std::set<int> Recorder::unique() const { return kinds_.unique({3, 1, 3}); }

std::map<std::string, int> Recorder::counts() const { return kinds_.counts({"a", "b", "a"}); }

std::map<int, std::string> Recorder::names() const { return kinds_.names(); }

std::unordered_map<std::string, int> Recorder::sizes() const { return kinds_.sizes(); }

std::optional<int> Recorder::find() const { return kinds_.find(3); }

std::optional<int> Recorder::miss() const { return kinds_.find(0); }

std::size_t Recorder::count() const { return kinds_.count(std::vector<int>(3, 1)); }

Meters Recorder::lengthen() const { return kinds_.lengthen(Meters(2.5)); }

Color Recorder::paint() const { return kinds_.paint(Color::red); }

std::string Recorder::prefix() const {
  static const char letters[] = {'a', 'b', 'c', 'x'};  // no NUL anywhere
  return kinds_.prefix(letters, 3);
}

std::vector<int> Recorder::grown() const {
  std::vector<int> v{1, 2};
  kinds_.grow(v);
  return v;
}

int Recorder::guarded() const {
  try {
    return kinds_.check(12);
  } catch (const Overflow& o) {
    return -o.code;
  }
}

int Recorder::small() const { return kinds_.small(); }

std::string Recorder::advanced() const {
  char text[] = "abc";  // its own copy, at an address no recording knows
  const char* p = text;
  kinds_.advance(p);
  return p;
}
