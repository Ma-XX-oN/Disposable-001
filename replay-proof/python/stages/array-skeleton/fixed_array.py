"""Array as RWF-API: define leaves it: the constructor written, the rest not yet."""

import replay


class Array:
  """A fixed-size array of numbers."""

  def __init__(self, n):
    self.data = [0] * n

  def set(self, i, v):
    raise replay.NotImplemented

  def get(self, i):
    raise replay.NotImplemented
