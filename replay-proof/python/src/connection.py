"""Connection: what a Pool hands out, the API below the Client."""


class Connection:
  """A named connection that can be closed."""

  def __init__(self, name):
    self._name = name
    self._open = True

  def name(self):
    return self._name

  def is_open(self):
    return self._open

  def close(self):
    self._open = False

  def open(self):
    self._open = True

  def send(self, text):
    """Returns the number of characters sent."""
    return len(text)
