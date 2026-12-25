// Connection: what a Pool hands out, the API below the Client.

#pragma once

#include <string>

/** A named connection that can be closed. */
class Connection {
 public:
  /** An unconnected Connection, with no name. */
  Connection();
  /** @param name The connection's name. */
  explicit Connection(const std::string& name);
  Connection(const Connection& other);
  /** Takes other's name; other is left unconnected. */
  Connection(Connection&& other) noexcept;
  Connection& operator=(const Connection& other);
  /** Takes other's name; other is left unconnected. */
  Connection& operator=(Connection&& other) noexcept;
  ~Connection();

  /** @return The name, or "" when unconnected. */
  std::string name() const;

  /** @return Whether it's open. */
  bool is_open() const;

  /** Closes it. */
  void close();

  /** Opens it. */
  void open();

  /** @return Its port; noexcept, so not yet written it can't throw. */
  int port() const noexcept;

  /** @param text Text to send. @return The number of characters sent. */
  int send(const std::string& text);

 private:
  std::string name_;
  bool open_ = false;
};
