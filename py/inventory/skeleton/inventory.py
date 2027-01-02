"""The Inventory as a skeleton: only its constructors are written."""
import replay


class BadCount(Exception):
  """Raised by Inventory.add when the number of copies isn't positive."""

  def __init__(self, copies):
    """Make the exception for a rejected number of copies; str() is "bad count <copies>"."""
    super().__init__(f"bad count {copies}")


class Inventory:
  """The copies of each title on the shelf."""

  def __init__(self):
    """An inventory with no titles."""
    self._copies = {}

  def add(self, title, copies):
    """Put copies of a title on the shelf: not written yet."""
    raise replay.NotImplemented

  def available(self, title):
    """Return the copies of a title on the shelf: not written yet."""
    raise replay.NotImplemented

  def take(self, title):
    """Take one copy of a title off the shelf: not written yet."""
    raise replay.NotImplemented

  def put_back(self, title):
    """Put one copy of a title back on the shelf: not written yet."""
    raise replay.NotImplemented

  def remove(self, title):
    """Remove a title and all its copies: not written yet."""
    raise replay.NotImplemented
