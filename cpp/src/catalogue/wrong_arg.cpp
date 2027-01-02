// catalogue/wrong_arg.cpp: the Catalogue with a wrong argument: lend() takes the reader, not the title.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

/** WRONG: passes the reader where the title goes. */
Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(reader)) throw NotAvailable(title);
  return Loan(title, reader);
}

int Catalogue::on_shelf(const std::string& title) const { return inv_.available(title); }

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
