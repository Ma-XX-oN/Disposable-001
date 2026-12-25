#include "gauge.h"

#include <algorithm>
#include <cmath>

Gauge::Gauge(const Meter& meter) : meter_(meter) {}

int Gauge::width() const {
  std::vector<int> v = meter_.values();
  return *std::max_element(v.begin(), v.end()) - *std::min_element(v.begin(), v.end());
}

bool Gauge::unset() const { return std::isnan(meter_.mean()); }

bool Gauge::unbounded() const { return std::isinf(meter_.limit()); }

bool Gauge::close() const { return std::fabs(meter_.ratio() - 0.3) < 1e-9; }

int Gauge::stretch() const { return meter_.span({1, 5}); }
