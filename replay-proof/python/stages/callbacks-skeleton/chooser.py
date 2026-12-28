"""The comparators as RWF-API: define leaves them: less() and Less.__call__ not written yet, so a
recording gives their answers; Chooser and smallest() written."""

import replay


def less(a, b):
  raise replay.NotImplemented


class Less:
  """A comparator, an object with __call__."""

  def __init__(self):
    pass

  def __call__(self, a, b):
    raise replay.NotImplemented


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
