// Ticket: a number a Pool hands out, trivially copyable, so it's copied and
// moved byte for byte, with no call.

#pragma once

/** A numbered ticket. */
class Ticket {
 public:
  /** Ticket 0. */
  Ticket();
  /** @param id The ticket's number. */
  explicit Ticket(int id);

  /** @return The ticket's number. */
  int id() const;

 private:
  int id_;
};
