// Keeper: an API under test that keeps what a Pool returns by value, and
// reads its out parameters.

#pragma once

#include <string>

#include "connection.h"
#include "pool.h"

/** Keeps a Connection from a Pool, initialised in place. */
class Keeper {
 public:
  /** @param pool Where its Connections come from; one is taken into the member. */
  explicit Keeper(Pool& pool);

  /** @param text Text to send. @return The number of characters sent. */
  int say(const std::string& text);

  /** Sends through a Connection of its own for this call. @return The number of characters sent. */
  int fresh(const std::string& text);

  /** @return The number of the pool's next Ticket. */
  int number();

  /** @return How many Connections the pool has left. */
  int count();

  /** @return "keeper" and the pool's names, joined with commas. */
  std::string report();

  /** @return Why the pool can't hand out another Connection, or "". */
  std::string try_take();

 private:
  Pool& pool_;
  Connection conn_;
};
