// Shop's dependencies as RWF-API: define leaves them: the constructors and
// destructors, the operator new and delete, the deleter and the function
// that makes objects for it written, as a skeleton writes them;
// Part::value(), Tagged::value(), Plain::value(), Conn::name() and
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

Tagged::Tagged(int value) : v(value) {}

Tagged::~Tagged() { v = -1; }

int Tagged::value() const { replay_not_implemented(); }

Plain::Plain() : v(12) {}

Plain::~Plain() { v = -1; }

int Plain::value() const { replay_not_implemented(); }

Pooled2::Pooled2(int value) : v(value) {}

void* Pooled2::operator new[](std::size_t n) { return ::operator new[](n); }

void Pooled2::operator delete[](void* p) { ::operator delete[](p); }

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

int conns_freed = 0;

void free_conn(Conn* c) {
  ++conns_freed;
  delete c;
}

FreedConn make_fconn(const std::string& name) { return FreedConn(new Conn(name), &free_conn); }

std::shared_ptr<Conn> make_shared_conn(const std::string& name) {
  return std::shared_ptr<Conn>(new Conn(name), ConnDeleter{});
}

Pool2::Pool2() = default;

std::unique_ptr<Conn, ConnDeleter> Pool2::open(const std::string&) const { replay_not_implemented(); }

FreedConn Pool2::open_plain(const std::string&) const { replay_not_implemented(); }

std::shared_ptr<Conn> Pool2::share(const std::string&) const { replay_not_implemented(); }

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

int Shop::connect_plain() const {
  int before = conns_freed;
  int length = 0;
  {
    FreedConn c = pool_.open_plain("db22");
    length = static_cast<int>(c->name().size());
  }
  return (conns_freed - before) * 100 + length;
}

int Shop::connect_shared() const {
  int before = ConnDeleter::deleted;
  int length = 0;
  {
    std::shared_ptr<Conn> c = pool_.share("db333");
    length = static_cast<int>(c->name().size());
  }
  return (ConnDeleter::deleted - before) * 100 + length;
}

int Shop::cookied() const {
  Tagged* a = new Tagged[2]{Tagged(8), Tagged(9)};
  int r = a[0].value() + a[1].value();
  delete[] a;
  return r;
}

int Shop::defaulted() const {
  Plain* a = new Plain[2];
  int r = a[0].value() + a[1].value();
  delete[] a;
  return r;
}

int Shop::own_array() const {
  Pooled2* a = new Pooled2[2]{Pooled2(13), Pooled2(14)};
  int r = a[0].v + a[1].v;
  delete[] a;
  return r;
}

int Shop::wide_array() const {
  Wide* a = new Wide[2]{Wide(15), Wide(16)};
  int r = a[0].v + a[1].v;
  delete[] a;
  return r;
}
