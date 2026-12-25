"""Pool as RWF-API: define leaves it: the constructor written, the rest not yet."""

import replay
from connection import Connection


class PoolEmpty(Exception):
  """Pool.take found no connection left."""


class Pool:
  """Hands out up to `size` Connections of their own, and shares one more."""

  def __init__(self, size):
    self._left = size
    self._shared = Connection('shared')

  def take(self) -> Connection:
    raise replay.NotImplemented

  def current(self) -> Connection:
    raise replay.NotImplemented

  def fill(self, names):
    raise replay.NotImplemented
