"""Stack: the consumer in the Replay proof, built on FixedArray."""

from fixedarray import FixedArray


class Stack:
  """A stack that stores its items in a FixedArray and keeps its own count."""

  def __init__(self, capacity):
    self.arr = FixedArray(capacity)
    self.n = 0

  def push(self, v):
    self.arr.set(self.n, v)  # PUSH-SET
    self.n += 1

  def pop(self):
    self.n -= 1
    return self.arr.get(self.n)

  def peek(self):
    return self.arr.get(self.n - 1)

  def size(self):
    return self.n
