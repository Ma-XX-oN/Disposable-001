"""The Inventory, written: the dependency the Catalogue lends books through."""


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
    """Put copies of a title on the shelf; BadCount unless copies is positive."""
    if copies <= 0:
      raise BadCount(copies)
    self._copies[title] = self._copies.get(title, 0) + copies

  def available(self, title):
    """Return the copies of a title on the shelf, 0 for an unknown title."""
    return self._copies.get(title, 0)

  def take(self, title):
    """Take one copy of a title off the shelf; return whether there was one."""
    if self._copies.get(title, 0) == 0:
      return False
    self._copies[title] -= 1
    return True

  def put_back(self, title):
    """Put one copy of a title back on the shelf."""
    self._copies[title] = self._copies.get(title, 0) + 1

  def remove(self, title):
    """Remove a title and all its copies."""
    self._copies.pop(title, None)
