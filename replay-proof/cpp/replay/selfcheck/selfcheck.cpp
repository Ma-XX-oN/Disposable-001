// Replay's self-check classes (selfcheck.h).

#include "selfcheck.h"

namespace replay_selfcheck {

namespace {
int destroyed = 0;
}

Slots::Slots(int n) : data_{}, n_(n) {}

int& Slots::operator[](int i) { return data_[i]; }

int Slots::operator[](int i) const { return data_[i]; }

template <class T>
Box<T>::Box(T v) : v_(v) {}

template <class T>
T Box<T>::get() const {
  return v_;
}

template class Box<int>;

Item::Item() : v_(10) {}

Item::Item(int v) : v_(v) {}

Item::~Item() {}

int Item::value() const { return v_; }

Ticket::Ticket(int n) : n_(n), pad_{} {}

Ticket::Ticket(const Ticket& other) : n_(other.n_), pad_{} {}

int Ticket::number() const { return n_; }

Office::Office() {}

Ticket Office::issue(int n) const { return Ticket(n); }

Ticket issue_free(int n) { return Ticket(n); }

Token::Token(int v, bool counted) : v(v), counted(counted) {}

Token::~Token() {
  if (counted) ++destroyed;
}

bool Token::operator==(const Token& other) const { return v == other.v; }

int destroyed_tokens() { return destroyed; }

int unwritten(Token) { replay_not_implemented(); }

Checker::Checker(const Office& office) : slots_(4), office_(office) {}

void Checker::fill(int v) { slots_[0] = v; }

int Checker::peek() const { return slots_[0]; }

int Checker::boxed(int v) const {
  Box<int> b(v);
  return b.get();
}

int Checker::made() const {
  Item* one = new Item(1);
  Item* two = new Item[2]{Item(2), Item(3)};
  Item* blank = new Item[2];
  Item plain(4);
  int sum = one->value() + two[0].value() + two[1].value() + blank[0].value() + blank[1].value() + plain.value();
  delete one;
  delete[] two;
  delete[] blank;
  return sum;
}

int Checker::ticket(int n) const {
  Ticket t = office_.issue(n);
  return t.number();
}

int Checker::ticket_free(int n) const {
  Ticket t = issue_free(n);
  return t.number();
}

int Checker::spend(int v) const {
  Token t(v);
  return unwritten(t);
}

}  // namespace replay_selfcheck
