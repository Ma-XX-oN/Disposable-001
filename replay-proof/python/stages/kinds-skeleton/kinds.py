"""Kinds as RWF-API: define leaves it: the constructors written, the rest not yet."""

import enum
import math

import replay


class Color(enum.Enum):
  """Colours: a recording writes one by its name, {"symbol": "Color.RED"}."""
  RED = 1
  GREEN = 2


class Name:
  """A value of the code's own: equal when its text is."""

  def __init__(self, text):
    self.text = text

  def __eq__(self, other):
    return isinstance(other, Name) and self.text == other.text

  def __hash__(self):
    return hash(self.text)

  def __repr__(self):
    return f'Name({self.text!r})'


class Overflow(Exception):
  """Raised for a value over 9; its constructor takes the value."""

  def __init__(self, code):
    super().__init__(f'overflow {code}')
    self.code = code


class Kinds:
  """Values of several kinds."""

  def __init__(self):
    pass

  def tag(self, name):
    raise replay.NotImplemented

  def pair(self, a, b):
    raise replay.NotImplemented

  def unique(self, values):
    raise replay.NotImplemented

  def raw(self, values):
    raise replay.NotImplemented

  def table(self):
    raise replay.NotImplemented

  def check(self, value):
    raise replay.NotImplemented

  def ratio(self):
    raise replay.NotImplemented

  def near(self, value):
    raise replay.NotImplemented

  def paint(self, color):
    raise replay.NotImplemented

  def small(self):
    raise replay.NotImplemented

  def grow(self, values):
    raise replay.NotImplemented

  def total(self, values):
    raise replay.NotImplemented

  def triple(self, value):
    raise replay.NotImplemented

  def longest(self, names):
    raise replay.NotImplemented

  def double(self, values):
    raise replay.NotImplemented


def within_limit(value):
  """Not part of Kinds: written."""
  return value < 10


def close_lists(a, b):
  """Not part of Kinds: written."""
  return len(a) == len(b) and all(math.isclose(x, y) for x, y in zip(a, b))
