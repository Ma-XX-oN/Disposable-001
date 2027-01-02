// catalogue/missing_call.cpp: the Catalogue with a missing call: lend() never takes the copy.
#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

/** WRONG: lends without taking a copy off the shelf. */
Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  return Loan(title, reader);
}

int Catalogue::on_shelf(const std::string& title) const { return inv_.available(title); }

void Catalogue::give_back(const Loan& loan) { inv_.put_back(loan.title()); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
