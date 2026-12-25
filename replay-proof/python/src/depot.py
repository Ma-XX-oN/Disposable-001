"""Depot: Connections given back, and handed out, the API below the Borrower."""

from connection import Connection


class Depot:
  """Keeps Connections given back, and hands out others."""

  def __init__(self):
    self._spares = []
    self._main = Connection('main')

  def give_back(self, c):
    self._spares.append(c)

  def spares(self):
    return len(self._spares)

  def find(self, name) -> Connection:
    """Its Connection of that name, or None."""
    return self._main if name == 'main' else None

  def take_open(self) -> Connection:
    """A new Connection, opened."""
    c = Connection('db9')
    c.open()
    return c
