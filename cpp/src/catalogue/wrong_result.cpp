// catalogue/wrong_result.cpp: the Catalogue with a wrong result: on_shelf() is one short.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(title)) throw NotAvailable(title);
  return Loan(title, reader);
}

/** WRONG: one fewer than the Inventory has. */
int Catalogue::on_shelf(const std::string& title) const { return inv_.available(title) - 1; }

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
