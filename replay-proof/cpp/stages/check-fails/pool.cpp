// Pool with a bug: take() hands out a closed Connection.

#include "pool.h"

PoolEmpty::PoolEmpty(const std::string& what) : std::runtime_error(what) {}

Pool::Pool(int size) : left_(size), shared_("shared") {}

Connection Pool::take() {
  if (left_ == 0) throw PoolEmpty("pool is empty");
  --left_;
  Connection c("db" + std::to_string(left_));
  c.close();
  return c;
}

Connection& Pool::current() { return shared_; }

Ticket Pool::ticket() { return Ticket(next_ticket_++); }
