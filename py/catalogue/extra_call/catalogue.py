"""The Catalogue with an extra call: on_shelf() asks the Inventory twice."""
from inventory import Inventory
from loan import Loan, NotAvailable


class Catalogue:
  """A library catalogue, lending the books its Inventory holds."""

  def __init__(self):
    """A catalogue with an empty inventory."""
    self.inventory = Inventory()

  def stock(self, title, copies):
    """Stock copies of a title; the Inventory's BadCount unless copies is positive."""
    self.inventory.add(title, copies)

  def lend(self, title, reader) -> Loan:
    """Lend a copy of a title to a reader; NotAvailable when no copy is on the shelf."""
    if not self.inventory.take(title):
      raise NotAvailable(title)
    return Loan(title, reader)

  def on_shelf(self, title) -> int:
    """WRONG for the implementation view: a second call to available(), with the same answer."""
    return self.inventory.available(title) if self.inventory.available(title) > 0 else 0

  def give_back(self, loan):
    """Take a lent copy back."""
    self.inventory.put_back(loan.title())

  def withdraw(self, title) -> int:
    """Withdraw a title from the catalogue; return how many copies were on the shelf."""
    copies = self.inventory.available(title)
    self.inventory.remove(title)
    return copies
