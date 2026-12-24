"""Array whose get() raises an exception no recording expects."""


class Array:
  """A fixed-size array of numbers."""

  def __init__(self, n):
    self.data = [0] * n

  def set(self, i, v):
    self.data[i] = v

  def get(self, i):
    raise IndexError('index out of range')
