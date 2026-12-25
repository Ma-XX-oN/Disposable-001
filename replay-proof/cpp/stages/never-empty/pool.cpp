// Pool with a bug: take() never runs out.

#include "pool.h"

PoolEmpty::PoolEmpty() : std::runtime_error("pool is empty") {}

PoolEmpty::PoolEmpty(const std::string& what) : std::runtime_error(what) {}

Pool::Pool(int size) : left_(size), shared_("shared") {}

Connection Pool::take() {
  --left_;
  return Connection("db" + std::to_string(left_));
}

Connection& Pool::current() { return shared_; }

Ticket Pool::ticket() { return Ticket(next_ticket_++); }

void Pool::size(int& n) const { n = left_; }

void Pool::fill(std::vector<std::string>& names) const { names.push_back(shared_.name()); }
