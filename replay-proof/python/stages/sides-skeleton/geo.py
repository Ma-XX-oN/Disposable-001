"""Square.sides, an override, not written yet: Plan calls it through a Shape, so a recording names it by the
override that runs. The rest of Geo written."""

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
    raise replay.NotImplemented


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
