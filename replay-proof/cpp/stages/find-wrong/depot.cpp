// Depot with a bug: find() returns its "main" Connection whatever the name.

#include "depot.h"

#include <utility>

Depot::Depot() : shared_(std::make_shared<Connection>("shared")), main_("main") {}

void Depot::give_back(Connection c) { spares_.push_back(std::move(c)); }

int Depot::spares() const { return static_cast<int>(spares_.size()); }

std::unique_ptr<Connection> Depot::make(const std::string& name) { return std::make_unique<Connection>(name); }

std::shared_ptr<Connection> Depot::share() { return shared_; }

Connection* Depot::find(const std::string&) { return &main_; }

Connection Depot::take_open() {
  Connection c("db9");
  c.open();
  return c;
}
