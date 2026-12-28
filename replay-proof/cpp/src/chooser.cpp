#include "chooser.h"

#include <cstddef>

bool less(int a, int b) { return a < b; }

Less::Less() = default;

bool Less::operator()(int a, int b) const { return a < b; }

namespace {

/** The smallest of values by cmp, which it calls once for each value after the first. */
template <class F>
int pick(const std::vector<int>& values, F&& cmp) {
  int best = values[0];
  for (std::size_t i = 1; i < values.size(); ++i)
    if (cmp(values[i], best)) best = values[i];
  return best;
}

}  // namespace

Chooser::Chooser() = default;

int Chooser::choose(const std::vector<int>& values, bool (*cmp)(int, int)) const { return pick(values, cmp); }

int Chooser::choose_by(const std::vector<int>& values, const Less& cmp) const { return pick(values, cmp); }

int Chooser::choose_value(const std::vector<int>& values, Less cmp) const { return pick(values, cmp); }

int smallest(const std::vector<int>& values) { return pick(values, less); }
