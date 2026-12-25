"""Connection with name() not written yet: a played-back Connection has no
state for it to read, so it depends on the Depot that hands them out."""

import replay


class Connection:
  """A named connection that can be closed."""

  def __init__(self, name):
    self._name = name
    self._open = True

  def name(self):
    raise replay.NotImplemented

  def is_open(self):
    return self._open

  def close(self):
    self._open = False

  def open(self):
    self._open = True

  def send(self, text):
    """Returns the number of characters sent."""
    return len(text)
