"""Loan and NotAvailable: the parts of the Catalogue's API every code state shares."""


class NotAvailable(Exception):
  """Raised by Catalogue.lend when no copy of the title is on the shelf."""

  def __init__(self, title):
    """Make the exception for a title; str() is "no copy of <title>"."""
    super().__init__(f"no copy of {title}")


class Loan:
  """A copy of a book lent to a reader."""

  def __init__(self, title, reader):
    """Record the book's title and who borrowed it."""
    self._title = title
    self._reader = reader

  def title(self):
    """Return the book's title."""
    return self._title

  def reader(self):
    """Return who borrowed the book."""
    return self._reader
