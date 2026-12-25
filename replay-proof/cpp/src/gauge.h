// Gauge: an API under test that works from a Meter's values.

#pragma once

#include "meter.h"

/** Reads a Meter. */
class Gauge {
 public:
  /** @param meter The Meter it reads. */
  explicit Gauge(const Meter& meter);

  /** @return The highest reading minus the lowest. */
  int width() const;

  /** @return Whether the Meter has no mean (NaN). */
  bool unset() const;

  /** @return Whether the Meter's limit is infinite. */
  bool unbounded() const;

  /** @return Whether the Meter's ratio is 0.3, within 1e-9. */
  bool close() const;

  /** @return The Meter's span of 1 and 5. */
  int stretch() const;

 private:
  const Meter& meter_;
};
