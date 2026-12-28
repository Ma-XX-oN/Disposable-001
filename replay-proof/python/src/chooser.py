"""Chooser: an API under test that calls back what it's given (stage 3d-1b), a function or an object
with __call__; and smallest(), a free function under test, which calls the free function less()."""


def less(a, b):
  """A comparator, a free function: whether a is less than b."""
  return a < b


class Less:
  """A comparator, an object with __call__."""

  def __init__(self):
    pass

  def __call__(self, a, b):
    """Whether a is less than b."""
    return a < b


def _pick(values, cmp):
  """The smallest of values by cmp, which it calls once for each value after the first."""
  best = values[0]
  for v in values[1:]:
    if cmp(v, best):
      best = v
  return best


class Chooser:
  """Picks the smallest of some values, by a comparator it's given."""

  def __init__(self):
    pass

  def choose(self, values, cmp):
    """The smallest of values by cmp."""
    return _pick(values, cmp)


def smallest(values):
  """The smallest of values, by less()."""
  return _pick(values, less)
