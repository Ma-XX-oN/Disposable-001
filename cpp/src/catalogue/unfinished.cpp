// catalogue/unfinished.cpp: the Catalogue with give_back() not written yet.
#include <Replay.hpp>

#include "catalogue.h"

Catalogue::Catalogue() = default;

void Catalogue::stock(const std::string& title, int copies) { inv_.add(title, copies); }

Loan Catalogue::lend(const std::string& title, const std::string& reader) {
  if (!inv_.take(title)) throw NotAvailable(title);
  return Loan(title, reader);
}

int Catalogue::on_shelf(const std::string& title) const { return inv_.available(title); }

/** Not written yet. */
void Catalogue::give_back(const Loan&) { replay_not_implemented(); }

int Catalogue::withdraw(const std::string& title) {
  int copies = inv_.available(title);
  inv_.remove(title);
  return copies;
}
