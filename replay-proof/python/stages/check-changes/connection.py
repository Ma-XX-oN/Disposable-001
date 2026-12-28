"""Connection.is_open, which a recording's check calls, changes what a later send returns: a query that
changes state. The runs with and without check calls then end differently."""

_probes = 0  # how many times is_open has been asked


class Connection:
  """A named connection that can be closed."""

  def __init__(self, name):
    self._name = name
    self._open = True

  def name(self):
    return self._name

  def is_open(self):
    global _probes  # pylint: disable=global-statement
    _probes += 1
    return self._open

  def close(self):
    self._open = False

  def open(self):
    self._open = True

  def send(self, text):
    """Returns the number of characters sent, plus a count it shouldn't have."""
    return len(text) + _probes
