"""Geo: the API below the Plan, with an abstract result (stage 3d-1a)."""

import abc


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
    """A new Square."""
    return Square()

  def borrow(self) -> Shape:
    """The Square Geo keeps."""
    return self.kept
