"""Gauge: an API under test that works from a Meter's values."""

import math


class Gauge:
  """Reads a Meter."""

  def __init__(self, meter):
    self.meter = meter

  def width(self):
    low, high = self.meter.bounds()
    return high - low

  def flagged(self):
    return 'high' in self.meter.tags()

  def first(self):
    return self.meter.raw()[0]

  def second(self):
    return self.meter.by_index()[1]

  def unset(self):
    return math.isnan(self.meter.mean())

  def unbounded(self):
    return math.isinf(self.meter.limit())

  def close(self):
    return abs(self.meter.ratio() - 0.3) < 1e-9

  def stretch(self):
    return self.meter.span((1, 5))
