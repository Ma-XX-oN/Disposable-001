// Connection::is_open(), which a recording's check calls, changes what a later
// send() returns: a "const" query that isn't. The runs with and without check
// calls then end differently.

#include "connection.h"

#include <utility>

namespace {
int probes = 0;  // how many times is_open() has been asked
}  // namespace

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

std::string Connection::name() const { return name_; }

bool Connection::is_open() const {
  ++probes;
  return open_;
}

void Connection::close() { open_ = false; }

void Connection::open() { open_ = true; }

int Connection::port() const noexcept { return 8080; }

int Connection::send(const std::string& text) { return static_cast<int>(text.size()) + probes; }
