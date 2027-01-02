// catalogue/side_effect.cpp: the Catalogue whose query on_shelf() changes state: it takes a copy.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(title)) throw NotAvailable(title);
  return Loan(title, reader);
}

/** WRONG: answers right, but takes a copy off the shelf as it does. */
int Catalogue::on_shelf(const std::string& title) const {
  int copies = inv_.available(title);
  const_cast<Inventory&>(inv_).take(title);
  return copies;
}

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
