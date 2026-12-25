// Connection as RWF-API: define leaves it: the constructors, assignments and
// destructor written, the rest not yet.

#include "connection.h"

#include <utility>

#include <Replay.hpp>

Connection::Connection() = default;

Connection::Connection(const std::string& name) : name_(name), open_(true) {}

Connection::Connection(const Connection& other) = default;

Connection::Connection(Connection&& other) noexcept : name_(std::move(other.name_)), open_(other.open_) {
  other.open_ = false;
}

Connection& Connection::operator=(const Connection& other) {
  name_ = other.name_;
  open_ = other.open_;
  return *this;
}

Connection& Connection::operator=(Connection&& other) noexcept {
  name_ = std::move(other.name_);
  open_ = other.open_;
  other.open_ = false;
  return *this;
}

Connection::~Connection() = default;

std::string Connection::name() const { replay_not_implemented(); }

bool Connection::is_open() const { replay_not_implemented(); }

void Connection::close() { replay_not_implemented(); }

void Connection::open() { replay_not_implemented(); }

int Connection::port() const noexcept { replay_not_implemented(); }

int Connection::send(const std::string&) { replay_not_implemented(); }
