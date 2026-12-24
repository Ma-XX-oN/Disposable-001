// Pool with a bug: take() throws PoolEmpty with another message.

#include "pool.h"

PoolEmpty::PoolEmpty(const std::string& what) : std::runtime_error(what) {}

Pool::Pool(int size) : left_(size), shared_("shared") {}

Connection Pool::take() {
  if (left_ == 0) throw PoolEmpty("no connection left");
  --left_;
  return Connection("db" + std::to_string(left_));
}

Connection& Pool::current() { return shared_; }

Ticket Pool::ticket() { return Ticket(next_ticket_++); }
