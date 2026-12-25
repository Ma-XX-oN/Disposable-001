"""Keeper: an API under test that keeps what a Pool returns, and reads what a
Pool writes into a list."""

from pool import PoolEmpty


class Keeper:
  """Keeps a Connection from a Pool."""

  def __init__(self, pool):
    self.pool = pool
    self.conn = pool.take()

  def say(self, text):
    return self.conn.send(text)

  def fresh(self, text):
    """Sends through a Connection of its own for this call."""
    c = self.pool.take()
    return c.send(text)

  def report(self):
    """'keeper' and the pool's names, joined with commas."""
    names = ['keeper']
    self.pool.fill(names)
    return ','.join(names)

  def try_take(self):
    """Why the pool can't hand out another Connection, or ''."""
    try:
      self.pool.take()
    except PoolEmpty as e:
      return str(e)
    return ''
