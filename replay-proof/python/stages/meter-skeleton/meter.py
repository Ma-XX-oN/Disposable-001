"""Meter as RWF-API: define leaves it: the constructor written, the rest not yet."""

import replay


class Meter:
  """Readings, and figures from them."""

  def __init__(self, readings):
    self._readings = list(readings)

  def bounds(self):
    raise replay.NotImplemented

  def tags(self):
    raise replay.NotImplemented

  def raw(self):
    raise replay.NotImplemented

  def by_index(self):
    raise replay.NotImplemented

  def mean(self):
    raise replay.NotImplemented

  def limit(self):
    raise replay.NotImplemented

  def ratio(self):
    raise replay.NotImplemented

  def span(self, pair):
    raise replay.NotImplemented
