// Borrower: an API under test that hands a Depot Connections by value and
// uses those it gets by pointer.

#pragma once

#include <string>

#include "connection.h"
#include "depot.h"

/** Uses a Depot's Connections. */
class Borrower {
 public:
  /** @param depot Its Depot. */
  explicit Borrower(Depot& depot);

  /** Gives the Depot a copy of its Connection. */
  void lend();

  /** Gives the Depot its Connection, moved. */
  void release();

  /** Sends through a new Connection of its own. @return The number of characters sent. */
  int spare_send(const std::string& text);

  /** Sends through the Depot's shared Connection. @return The number of characters sent. */
  int shared_send(const std::string& text);

  /** @param name A name. @return The length of the name of the Depot's Connection of that name, or -1. */
  int look(const std::string& name);

  /** @return Its Connection's port. */
  int port() const;

  /** Sends through a new opened Connection. @return The number of characters sent. */
  int fresh_open(const std::string& text);

  /** Opens its Connection again. */
  void reopen();

  /** Sends through a Connection it makes with `new`. @return The number of characters sent. */
  int spare_raw(const std::string& text);

  /** Sends through a Connection it makes with std::make_unique. @return The number of characters sent. */
  int made(const std::string& text);

 private:
  Depot& depot_;
  Connection conn_;
};
