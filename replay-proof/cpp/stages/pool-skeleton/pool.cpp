// Pool as RWF-API: define leaves it: the constructors written, the rest not yet.

#include "pool.h"

#include <Replay.hpp>

PoolEmpty::PoolEmpty() : std::runtime_error("pool is empty") {}

PoolEmpty::PoolEmpty(const std::string& what) : std::runtime_error(what) {}

Pool::Pool(int size) : left_(size), shared_("shared") {}

Connection Pool::take() { replay_not_implemented(); }

Connection& Pool::current() { replay_not_implemented(); }

Ticket Pool::ticket() { replay_not_implemented(); }

void Pool::size(int&) const { replay_not_implemented(); }

void Pool::fill(std::vector<std::string>&) const { replay_not_implemented(); }
