// Client with a bug: attach() moves the pool's shared Connection away instead
// of copying it.

#include "client.h"

#include <utility>

Client::Client(Pool& pool) : pool_(pool) {}

std::string Client::connect() {
  try {
    conn_ = pool_.take();
  } catch (const PoolEmpty& e) {
    return e.what();
  }
  return "";
}

void Client::attach() { conn_ = std::move(pool_.current()); }

int Client::say(const std::string& text) { return conn_.send(text); }

int Client::once(const std::string& text) {
  Connection c("spare");
  c = pool_.take();
  return c.send(text);
}

int Client::stamp() {
  ticket_ = pool_.ticket();
  return ticket_.id();
}
