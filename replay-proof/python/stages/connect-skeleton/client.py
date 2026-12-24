"""Client as RWF-API: define leaves it: connect() not written yet."""

import copy

import replay
from pool import PoolEmpty  # pylint: disable=unused-import  # the module's imports, as when written


class Client:
  """Sends text through a Connection from a Pool."""

  def __init__(self, pool):
    self.pool = pool
    self.conn = None

  def connect(self):
    raise replay.NotImplemented

  def attach(self):
    """Uses its own copy of the pool's shared Connection."""
    self.conn = copy.copy(self.pool.current())

  def say(self, text):
    return self.conn.send(text)

  def once(self, text):
    """Sends text through a Connection taken for this call only."""
    c = self.pool.take()
    return c.send(text)
