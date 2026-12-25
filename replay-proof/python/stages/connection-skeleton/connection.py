"""Connection as RWF-API: define leaves it: the constructor written, the rest not yet."""

import replay


class Connection:
  """A named connection that can be closed."""

  def __init__(self, name):
    self._name = name
    self._open = True

  def name(self):
    raise replay.NotImplemented

  def is_open(self):
    raise replay.NotImplemented

  def close(self):
    raise replay.NotImplemented

  def open(self):
    raise replay.NotImplemented

  def send(self, text):
    raise replay.NotImplemented
