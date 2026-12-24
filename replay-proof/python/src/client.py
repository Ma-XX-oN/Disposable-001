"""Client: the API under test, built on a Pool and its Connections."""

import copy

from pool import PoolEmpty


class Client:
  """Sends text through a Connection from a Pool."""

  def __init__(self, pool):
    self.pool = pool
    self.conn = None

  def connect(self):
    """Takes a Connection of its own; returns '' or why it couldn't."""
    try:
      self.conn = self.pool.take()
    except PoolEmpty as e:
      return str(e)
    return ''

  def attach(self):
    """Uses its own copy of the pool's shared Connection."""
    self.conn = copy.copy(self.pool.current())

  def say(self, text):
    return self.conn.send(text)

  def once(self, text):
    """Sends text through a Connection taken for this call only."""
    c = self.pool.take()
    return c.send(text)
