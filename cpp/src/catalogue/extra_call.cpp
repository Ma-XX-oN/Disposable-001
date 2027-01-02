// catalogue/extra_call.cpp: the Catalogue with an extra call: on_shelf() asks the Inventory twice.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(title)) throw NotAvailable(title);
  return Loan(title, reader);
}

/** WRONG for the implementation view: a second call to available(), with the same answer. */
int Catalogue::on_shelf(const std::string& title) const {
  return inv_.available(title) > 0 ? inv_.available(title) : 0;
}

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
