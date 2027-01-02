// catalogue/broken.cpp: the Catalogue that doesn't compile: withdraw() calls a function Inventory lacks.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(title)) throw NotAvailable(title);
  return Loan(title, reader);
}

int Catalogue::on_shelf(const std::string& title) const { return inv_.available(title); }

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

/** BROKEN: Inventory has no count(). */
int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.count(title);
  inv_.remove(title);
  return copies;
}
