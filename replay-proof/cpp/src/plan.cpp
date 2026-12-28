#include "plan.h"

Plan::Plan(const Geo& geo) : geo_(geo) {}

double Plan::reach() const {
  Vec3 v = geo_.origin();
  return v.norm2();
}

long long Plan::total() const {
  Triple t = geo_.triple();
  return t.sum();
}

int Plan::label() const {
  std::unique_ptr<Shape> s = geo_.make();
  int sides = s->sides();  // first: the order of a sum's operands is unspecified
  return sides * 10 + s->id();
}

int Plan::borrowed() const { return geo_.borrow().sides(); }

// Each counts the same call twice: through the function the recording names,
// which is hooked, and through its twin, which isn't, so the difference is
// what a hook adds or removes, whatever the ABI does itself. (With MSVC,
// passing Token{7} in a register destroys two Tokens even without Replay.)

long long Plan::spent() const {
  int before = Token::destroyed;
  long long id = geo_.spend(Token{7});
  int hooked = Token::destroyed - before;
  before = Token::destroyed;
  geo_.spend_plain(Token{7});
  int plain = Token::destroyed - before;
  return (hooked - plain) * 100 + id;
}

long long Plan::rented() const {
  Lease l(5);
  int copies = Lease::copies, destroyed = Lease::destroyed;
  long long id = geo_.rent(l);
  int hooked_copies = Lease::copies - copies, hooked_destroyed = Lease::destroyed - destroyed;
  copies = Lease::copies;
  destroyed = Lease::destroyed;
  geo_.rent_plain(l);
  int plain_copies = Lease::copies - copies, plain_destroyed = Lease::destroyed - destroyed;
  return (hooked_copies - plain_copies) * 1000 + (hooked_destroyed - plain_destroyed) * 100 + id;
}
