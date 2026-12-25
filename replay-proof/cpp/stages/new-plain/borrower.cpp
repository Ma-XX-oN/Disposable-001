// Borrower with a bug, as far as the recording goes: spare_raw() constructs a
// local Connection where the recording has a `new` expression.

#include "borrower.h"

#include <utility>

Borrower::Borrower(Depot& depot) : depot_(depot), conn_("mine") {}

void Borrower::lend() { depot_.give_back(conn_); }

void Borrower::release() { depot_.give_back(std::move(conn_)); }

int Borrower::spare_send(const std::string& text) {
  std::unique_ptr<Connection> c = depot_.make("spare");
  return c->send(text);
}

int Borrower::shared_send(const std::string& text) {
  std::shared_ptr<Connection> s = depot_.share();
  return s->send(text);
}

int Borrower::look(const std::string& name) {
  Connection* c = depot_.find(name);
  return c ? static_cast<int>(c->name().size()) : -1;
}

int Borrower::port() const { return conn_.port(); }

int Borrower::fresh_open(const std::string& text) {
  Connection c = depot_.take_open();
  return c.send(text);
}

void Borrower::reopen() { conn_.open(); }

int Borrower::spare_raw(const std::string& text) {
  Connection c("raw");
  return c.send(text);
}

int Borrower::made(const std::string& text) {
  std::unique_ptr<Connection> c = std::make_unique<Connection>("made");
  return c->send(text);
}
