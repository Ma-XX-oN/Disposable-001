// Client: the API under test, built on a Pool and its Connections.

#pragma once

#include <string>

#include "connection.h"
#include "pool.h"
#include "ticket.h"

/** Sends text through a Connection from a Pool. */
class Client {
 public:
  /** @param pool Where it gets its Connections. */
  explicit Client(Pool& pool);

  /** Takes a Connection of its own. @return "" or why it couldn't. */
  std::string connect();

  /** Uses its own copy of the pool's shared Connection. */
  void attach();

  /** @param text Text to send. @return The number of characters sent. */
  int say(const std::string& text);

  /** Sends text through a Connection taken for this call only. @return The number of characters sent. */
  int once(const std::string& text);

  /** Takes the pool's next Ticket. @return Its number. */
  int stamp();

 private:
  Pool& pool_;
  Connection conn_;
  Ticket ticket_;
};
