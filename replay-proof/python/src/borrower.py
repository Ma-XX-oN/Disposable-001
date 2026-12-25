"""Borrower: an API under test that gives a Depot Connections and uses those it finds."""

import copy

from connection import Connection


class Borrower:
  """Uses a Depot's Connections."""

  def __init__(self, depot):
    self.depot = depot
    self.conn = Connection('mine')

  def lend(self):
    """Gives the Depot a copy of its Connection."""
    self.depot.give_back(copy.copy(self.conn))

  def release(self):
    """Gives the Depot its Connection."""
    self.depot.give_back(self.conn)

  def look(self, name):
    """The length of the name of the Depot's Connection of that name, or -1."""
    c = self.depot.find(name)
    return len(c.name()) if c is not None else -1

  def fresh_open(self, text):
    """Sends through a new opened Connection."""
    c = self.depot.take_open()
    return c.send(text)

  def reopen(self):
    self.conn.open()
