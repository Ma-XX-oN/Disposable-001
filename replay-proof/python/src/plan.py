"""Plan: an API under test on a Geo (stage 3d-1a)."""


class Plan:
  """Uses a Geo's shapes."""

  def __init__(self, geo):
    self.geo = geo

  def label(self):
    """A new shape's sides times 10, plus its id."""
    s = self.geo.make()
    return s.sides() * 10 + s.id()

  def borrowed(self):
    """The borrowed shape's sides."""
    return self.geo.borrow().sides()
