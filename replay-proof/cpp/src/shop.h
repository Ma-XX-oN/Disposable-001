// Shop: an API under test that makes Parts in every kind of `new` (stage
// 3d-2) and `new[]` (stage 3e), and gets a Conn with a custom deleter from a
// Pool2.

#pragma once

#include <cstddef>
#include <memory>
#include <string>

/** A part, made by every kind of `new` and as a local. */
struct Part {
  explicit Part(int v);
  /** @return The value it was made with. */
  int value() const;
  int v;
};

/** A part with its own operator new and delete: a class-specific `new`. */
struct Pooled {
  explicit Pooled(int v);
  static void* operator new(std::size_t n);
  static void operator delete(void* p);
  int v;
};

/** An over-aligned part: an aligned `new`, and an aligned `new[]`. */
struct alignas(64) Wide {
  explicit Wide(int v);
  int v;
};

/** A part with a destructor of its own, so a `new[]` of it keeps a count before the elements. */
struct Tagged {
  explicit Tagged(int v);
  ~Tagged();
  /** @return The value it was made with. */
  int value() const;
  int v;
};

/**
 * A part made by its default constructor, as each element of a `new
 * Plain[2]` is: with MSVC, from its runtime's vector constructor iterator.
 */
struct Plain {
  Plain();
  ~Plain();
  /** @return 12. */
  int value() const;
  int v;
};

/** A part with its own operator new[] and delete[]: a class-specific `new[]`. */
struct Pooled2 {
  explicit Pooled2(int v);
  static void* operator new[](std::size_t n);
  static void operator delete[](void* p);
  int v;
};

/** A connection, which only its deleter frees. */
class Conn {
 public:
  explicit Conn(std::string name);
  /** @return Its name. */
  const std::string& name() const;

 private:
  std::string name_;
};

/** Frees a Conn, counting how many it has freed. */
struct ConnDeleter {
  void operator()(Conn* c) const;
  static int deleted;
};

/** The function that makes objects for ConnDeleter: written with the skeleton, as a constructor is. */
std::unique_ptr<Conn, ConnDeleter> make_conn(const std::string& name);

/** A Conn freed by a function, which counts how many it has freed. */
using FreedConn = std::unique_ptr<Conn, void (*)(Conn*)>;

/** Frees a Conn: a deleter that is a function. */
void free_conn(Conn* c);

/** How many Conns free_conn has freed. */
extern int conns_freed;

/** The function that makes objects for free_conn: written with the skeleton, as a constructor is. */
FreedConn make_fconn(const std::string& name);

/**
 * The function that makes the Conns Pool2::share gives: shared, and freed by
 * ConnDeleter, which a std::shared_ptr's type doesn't show. Written with the
 * skeleton, as a constructor is.
 */
std::shared_ptr<Conn> make_shared_conn(const std::string& name);

/** Opens connections. */
class Pool2 {
 public:
  Pool2();
  /** @return A new connection named name. */
  std::unique_ptr<Conn, ConnDeleter> open(const std::string& name) const;
  /** @return A new connection named name, which free_conn frees. */
  FreedConn open_plain(const std::string& name) const;
  /** @return A new connection named name, shared, which ConnDeleter frees. */
  std::shared_ptr<Conn> share(const std::string& name) const;
};

/** Makes parts, and uses a connection. */
class Shop {
 public:
  /** @param pool The Pool2 it gets connections from. */
  explicit Shop(const Pool2& pool);
  /** @return The value of a Part made by `new`, then deleted. */
  int single() const;
  /** @return The value of a Part made by `new (std::nothrow)`. */
  int nothrow() const;
  /** @return The value of a Pooled made by its own operator new. */
  int pooled() const;
  /** @return The value of a Wide made by an aligned `new`. */
  int wide() const;
  /** @return The sum of the values of two Parts made by one `new[]`. */
  int many() const;
  /** @return The value of a local Part: a plain construction. */
  int local() const;
  /** @return 100 times the Conns its deleter freed, plus the name's length. */
  int connect() const;
  /** @return 100 times the Conns free_conn freed, plus the name's length. */
  int connect_plain() const;
  /** @return 100 times the Conns ConnDeleter freed, plus the name's length, through a std::shared_ptr. */
  int connect_shared() const;
  /** @return The sum of the values of two Tagged made by one `new[]`, which keeps a count before them. */
  int cookied() const;
  /** @return The sum of the values of two Plain made by `new Plain[2]`, each by its default constructor. */
  int defaulted() const;
  /** @return The sum of the values of two Pooled2 made by their own operator new[]. */
  int own_array() const;
  /** @return The sum of the values of two Wide made by an aligned `new[]`. */
  int wide_array() const;

 private:
  const Pool2& pool_;
};
