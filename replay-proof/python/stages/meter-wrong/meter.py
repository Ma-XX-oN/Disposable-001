"""Meter with a bug: bounds() returns a list, where the recording's `type` says tuple."""

import math


class Meter:
  """Readings, and figures from them."""

  def __init__(self, readings):
    self._readings = list(readings)

  def bounds(self):
    """(lowest, highest), a tuple."""
    return [min(self._readings), max(self._readings)]

  def tags(self):
    """A set."""
    return {'high', 'low'}

  def raw(self):
    """The readings as bytes."""
    return bytes(self._readings)

  def by_index(self):
    """A dict from each reading's index to the reading."""
    return dict(enumerate(self._readings))

  def mean(self):
    """NaN when there are no readings."""
    return sum(self._readings) / len(self._readings) if self._readings else math.nan

  def limit(self):
    """Infinity, since no limit is set."""
    return math.inf

  def ratio(self):
    """0.1 + 0.2, which isn't exactly 0.3."""
    return 0.1 + 0.2

  def span(self, pair):
    """The second of a pair minus the first."""
    return pair[1] - pair[0]
