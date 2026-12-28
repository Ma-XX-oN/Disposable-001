// Shop's dependencies as RWF-API: define leaves them: the constructors, the
// operator new and delete, the deleter and the function that makes objects
// for it written, as a skeleton writes them; Part::value(), Conn::name() and
// Pool2::open() not yet. Shop written.

#include "shop.h"

#include <Replay.hpp>

#include <new>
#include <utility>

Part::Part(int value) : v(value) {}

int Part::value() const { replay_not_implemented(); }

Pooled::Pooled(int value) : v(value) {}

void* Pooled::operator new(std::size_t n) { return ::operator new(n); }

void Pooled::operator delete(void* p) { ::operator delete(p); }

Wide::Wide(int value) : v(value) {}

Conn::Conn(std::string name) : name_(std::move(name)) {}

const std::string& Conn::name() const { replay_not_implemented(); }

int ConnDeleter::deleted = 0;

void ConnDeleter::operator()(Conn* c) const {
  ++deleted;
  delete c;
}

std::unique_ptr<Conn, ConnDeleter> make_conn(const std::string& name) {
  return std::unique_ptr<Conn, ConnDeleter>(new Conn(name));
}

Pool2::Pool2() = default;

std::unique_ptr<Conn, ConnDeleter> Pool2::open(const std::string&) const { replay_not_implemented(); }

Shop::Shop(const Pool2& pool) : pool_(pool) {}

int Shop::single() const {
  Part* p = new Part(1);
  int r = p->value();
  delete p;
  return r;
}

int Shop::nothrow() const {
  Part* p = new (std::nothrow) Part(2);
  int r = p->value();
  delete p;
  return r;
}

int Shop::pooled() const {
  Pooled* p = new Pooled(3);
  int r = p->v;
  delete p;
  return r;
}

int Shop::wide() const {
  Wide* w = new Wide(4);
  int r = w->v;
  delete w;
  return r;
}

int Shop::many() const {
  Part* a = new Part[2]{Part(5), Part(6)};
  int r = a[0].value() + a[1].value();
  delete[] a;
  return r;
}

int Shop::local() const {
  Part p(7);
  return p.value();
}

int Shop::connect() const {
  int before = ConnDeleter::deleted;
  int length = 0;
  {
    std::unique_ptr<Conn, ConnDeleter> c = pool_.open("db1");
    length = static_cast<int>(c->name().size());
  }
  return (ConnDeleter::deleted - before) * 100 + length;
}
