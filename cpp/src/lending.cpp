// lending.cpp: Loan and NotAvailable, the parts of the Catalogue's API every code state shares.
#include "catalogue.h"

NotAvailable::NotAvailable(const std::string& title)
  : std::runtime_error("no copy of " + title) {}

Loan::Loan(const std::string& title, const std::string& reader)
  : title_(title), reader_(reader) {}

std::string Loan::title() const { return title_; }

std::string Loan::reader() const { return reader_; }
