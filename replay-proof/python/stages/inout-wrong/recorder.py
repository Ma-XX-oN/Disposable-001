"""Recorder with a bug: doubled() passes another number.

Recorder: an API under test that passes Kinds values and returns what it gets back (stage 3c)."""

from kinds import Color, Name, Overflow


class Recorder:
  """Asks a Kinds for one value of each kind."""

  def __init__(self, kinds):
    self.kinds = kinds

  def tag(self):
    return self.kinds.tag(Name('started'))

  def pair(self):
    return self.kinds.pair(1, 'one')

  def unique(self):
    return self.kinds.unique([3, 1, 3])

  def raw(self):
    return self.kinds.raw([104, 105])

  def table(self):
    return self.kinds.table()

  def near(self):
    return self.kinds.near(0.1 + 0.2)

  def paint(self):
    return self.kinds.paint(Color.RED)

  def grown(self):
    """[1, 2] after Kinds.grow has appended to it."""
    values = [1, 2]
    self.kinds.grow(values)
    return values

  def guarded(self):
    """Kinds.check(12), or minus the code of the Overflow it raises."""
    try:
      return self.kinds.check(12)
    except Overflow as e:
      return -e.code

  def small(self):
    return self.kinds.small()

  def doubled(self):
    """[0.1 + 0.2] after Kinds.double has doubled it: about [0.6]."""
    values = [0.4]  # wrong: the recording says about 0.3
    self.kinds.double(values)
    return values
