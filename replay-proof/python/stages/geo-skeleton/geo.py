"""Geo as RWF-API: define leaves it: its constructor written, the rest not yet; the shapes written."""

import abc

import replay


class Shape(abc.ABC):
  """A shape; abstract, so a played-back one is built as the class `type` names."""

  @abc.abstractmethod
  def sides(self):
    """How many sides it has."""

  def id(self):
    """7."""
    return 7


class Square(Shape):
  """A square."""

  def sides(self):
    return 4


class Geo:
  """Gives shapes."""

  def __init__(self):
    self.kept = Square()

  def make(self) -> Shape:
    raise replay.NotImplemented

  def borrow(self) -> Shape:
    raise replay.NotImplemented
