"""FixedArray: the provider (dependency) in the Replay proof."""

from replay_hook import replay


class FixedArray:
  """A fixed-size array of numbers."""

  @replay
  def __init__(self, n):
    self.data = [0] * n

  @replay
  def set(self, i, v):
    self.data[i] = v

  @replay
  def get(self, i):
    return self.data[i]
