// Depot: Connections given back by value, and handed out by smart and raw
// pointer, the API below the Borrower.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "connection.h"

/** Keeps Connections given back, and hands out others. */
class Depot {
 public:
  /** Its own "shared" and "main" Connections. */
  Depot();

  /** @param c A Connection given back, by value: the caller copies or moves it in. */
  void give_back(Connection c);

  /** @return How many Connections were given back. */
  int spares() const;

  /** @param name Its name. @return A new Connection, the caller's own. */
  std::unique_ptr<Connection> make(const std::string& name);

  /** @return Its "shared" Connection, shared with the caller. */
  std::shared_ptr<Connection> share();

  /** @param name A name. @return Its Connection of that name, which it keeps, or null. */
  Connection* find(const std::string& name);

  /** @return A new Connection, opened. */
  Connection take_open();

 private:
  std::vector<Connection> spares_;
  std::shared_ptr<Connection> shared_;
  Connection main_;
};
