"""Kinds with the comparator within_limit() not written yet.

Kinds: values of types the code defines, the API below the Recorder (stage 3c)."""

import enum

import replay
import math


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
    """A Name with the same text."""
    return Name(name.text)

  def pair(self, a, b):
    """A tuple."""
    return (a, b)

  def unique(self, values):
    """A set."""
    return set(values)

  def raw(self, values):
    """bytes."""
    return bytes(values)

  def table(self):
    """A dict whose keys aren't strings."""
    return {1: 'one', 2: 'two'}

  def check(self, value):
    """value; raises Overflow(value) when it's over 9."""
    if value > 9:
      raise Overflow(value)
    return value

  def ratio(self):
    """0.1 + 0.2, which isn't exactly 0.3."""
    return 0.1 + 0.2

  def near(self, value):
    """value itself."""
    return value

  def paint(self, color):
    """The colour after color."""
    return Color.GREEN if color is Color.RED else Color.RED

  def small(self):
    """3, a value a recording may check against a bound."""
    return 3

  def grow(self, values):
    """Appends to values the number after its length: [1, 2] becomes [1, 2, 3]."""
    values.append(len(values) + 1)

  def total(self, values):
    """The sum of values."""
    return sum(values)

  def triple(self, value):
    """value three times, in a list."""
    return [value, value, value]

  def longest(self, names):
    """The Name in names with the longest text: that object itself, not a copy."""
    return max(names, key=lambda n: len(n.text))

  def double(self, values):
    """Doubles each number in values, in place."""
    values[:] = [2 * v for v in values]


def within_limit(value):
  """A comparator a recording can name in a `compare`: whether value is under 10."""
  raise replay.NotImplemented


def close_lists(a, b):
  """A comparator for lists of numbers: of one length, each pair close by math.isclose."""
  return len(a) == len(b) and all(math.isclose(x, y) for x, y in zip(a, b))
