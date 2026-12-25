"""Depot as RWF-API: define leaves it: the constructor written, the rest not yet."""

import replay
from connection import Connection


class Depot:
  """Keeps Connections given back, and hands out others."""

  def __init__(self):
    self._spares = []
    self._main = Connection('main')

  def give_back(self, c):
    raise replay.NotImplemented

  def spares(self):
    raise replay.NotImplemented

  def find(self, name) -> Connection:
    raise replay.NotImplemented

  def take_open(self) -> Connection:
    raise replay.NotImplemented
