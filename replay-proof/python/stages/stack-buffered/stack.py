"""Stack that buffers pushes and writes them to its Array only on pop.

Correct as a stack, so it passes the surface view; its calls into the Array
come in a different order from the contract's `calls`.
"""

from fixed_array import Array


class Stack:
  """A stack that stores its items in an Array and keeps its own count."""

  def __init__(self, capacity):
    self.a = Array(capacity)
    self.n = 0
    self.pending = []

  def push(self, v):
    self.pending.append(v)

  def pop(self):
    for v in self.pending:
      self.a.set(self.n, v)
      self.n += 1
    self.pending = []
    self.n -= 1
    return self.a.get(self.n)
