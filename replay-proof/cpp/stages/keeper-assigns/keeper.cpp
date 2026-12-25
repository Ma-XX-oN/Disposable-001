// Keeper with a bug: its constructor assigns the Connection to its member
// rather than initialising the member with it.

#include "keeper.h"

#include <vector>

Keeper::Keeper(Pool& pool) : pool_(pool) { conn_ = pool.take(); }

int Keeper::say(const std::string& text) { return conn_.send(text); }

int Keeper::fresh(const std::string& text) {
  Connection c = pool_.take();
  return c.send(text);
}

int Keeper::number() {
  Ticket t = pool_.ticket();
  return t.id();
}

int Keeper::count() {
  int n = -1;
  pool_.size(n);
  return n;
}

std::string Keeper::report() {
  std::vector<std::string> names{"keeper"};
  pool_.fill(names);
  std::string out;
  for (const std::string& name : names) out += (out.empty() ? "" : ",") + name;
  return out;
}

std::string Keeper::try_take() {
  try {
    pool_.take();
  } catch (const PoolEmpty& e) {
    return e.what();
  }
  return "";
}
