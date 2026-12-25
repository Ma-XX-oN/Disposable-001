// Meter: readings and figures from them, the API below the Gauge.

#pragma once

#include <vector>

/** Readings, and figures from them. */
class Meter {
 public:
  /** @param readings The readings. */
  explicit Meter(const std::vector<int>& readings);

  /** @return The readings. */
  std::vector<int> values() const;

  /** @return Their mean; NaN when there are none. */
  double mean() const;

  /** @return The limit: infinity, since none is set. */
  double limit() const;

  /** @return 0.1 + 0.2, which isn't exactly 0.3. */
  double ratio() const;

  /** @param pair Two readings. @return The second minus the first. */
  int span(const std::vector<int>& pair) const;

 private:
  std::vector<int> readings_;
};
