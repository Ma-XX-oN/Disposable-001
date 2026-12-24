"""Stack that also builds a scratch Array it doesn't keep."""

from fixed_array import Array


class Stack:
  """A stack that stores its items in an Array and keeps its own count."""

  def __init__(self, capacity):
    self.a = Array(capacity)
    scratch = Array(capacity)  # pylint: disable=unused-variable
    self.n = 0

  def push(self, v):
    self.a.set(self.n, v)
    self.n += 1

  def pop(self):
    self.n -= 1
    return self.a.get(self.n)
