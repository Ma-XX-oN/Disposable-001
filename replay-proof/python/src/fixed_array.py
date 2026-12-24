"""Array: a fixed-size array of numbers, the API below the Stack."""


class Array:
  """A fixed-size array of numbers."""

  def __init__(self, n):
    self.data = [0] * n

  def set(self, i, v):
    self.data[i] = v

  def get(self, i):
    return self.data[i]
