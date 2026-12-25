// Pool: hands out Connections and Tickets, the API below the Client.

#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "connection.h"
#include "ticket.h"

/** Pool::take found no connection left. */
class PoolEmpty : public std::runtime_error {
 public:
  /** "pool is empty". */
  PoolEmpty();
  /** @param what Why. */
  explicit PoolEmpty(const std::string& what);
};

/** Hands out up to `size` Connections of their own, and shares one more. */
class Pool {
 public:
  /** @param size How many Connections take() hands out. */
  explicit Pool(int size);

  /** @return A new Connection, the caller's own. @throws PoolEmpty when none is left. */
  Connection take();

  /** @return The shared Connection, which callers copy rather than keep. */
  Connection& current();

  /** @return The next Ticket, from 7. */
  Ticket ticket();

  /** @param n Set to how many Connections take() has left. */
  void size(int& n) const;

  /** @param names The shared Connection's name is appended. */
  void fill(std::vector<std::string>& names) const;

 private:
  int left_;
  int next_ticket_ = 7;
  Connection shared_;
};
