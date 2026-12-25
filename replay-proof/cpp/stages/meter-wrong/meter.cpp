// Meter with a bug: ratio() is 0.31, outside the recording's epsilon of 0.3.

#include "meter.h"

#include <cmath>
#include <limits>

Meter::Meter(const std::vector<int>& readings) : readings_(readings) {}

std::vector<int> Meter::values() const { return readings_; }

double Meter::mean() const {
  if (readings_.empty()) return std::numeric_limits<double>::quiet_NaN();
  double sum = 0;
  for (int r : readings_) sum += r;
  return sum / static_cast<double>(readings_.size());
}

double Meter::limit() const { return std::numeric_limits<double>::infinity(); }

double Meter::ratio() const { return 0.31; }

int Meter::span(const std::vector<int>& pair) const { return pair[1] - pair[0]; }
