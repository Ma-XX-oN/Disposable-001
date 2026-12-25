"""Pool with a bug: take() raises PoolEmpty with another message."""

from connection import Connection


class PoolEmpty(Exception):
  """Pool.take found no connection left."""


class Pool:
  """Hands out up to `size` Connections of their own, and shares one more."""

  def __init__(self, size):
    self._left = size
    self._shared = Connection('shared')

  def take(self) -> Connection:
    """A new Connection, the caller's own."""
    if self._left == 0:
      raise PoolEmpty('no connection left')
    self._left -= 1
    return Connection(f'db{self._left}')

  def current(self) -> Connection:
    """The shared Connection, which callers copy rather than keep."""
    return self._shared

  def fill(self, names):
    """Appends the shared Connection's name to `names`."""
    names.append(self._shared.name())
