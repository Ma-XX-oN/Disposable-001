#include "ticket.h"

Ticket::Ticket() : id_(0) {}

Ticket::Ticket(int id) : id_(id) {}

int Ticket::id() const { return id_; }
