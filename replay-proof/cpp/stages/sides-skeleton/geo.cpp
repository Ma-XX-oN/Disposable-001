// Square::sides(), a virtual function's override, not written yet: Plan calls
// it through a Shape, so a recording names it by the override that runs. The
// rest of Geo written.

#include "geo.h"

#include <Replay.hpp>

double Vec3::norm2() const { return x * x + y * y + z * z; }

long long Triple::sum() const { return a + b + c; }

Shape::~Shape() = default;

int Shape::id() const { return 7; }

int Square::sides() const { replay_not_implemented(); }

int Token::destroyed = 0;

Token::~Token() { ++destroyed; }

int Lease::copies = 0;
int Lease::destroyed = 0;

Lease::Lease(long long v) : id(v) {}

Lease::Lease(const Lease& other) : id(other.id) { ++copies; }

Lease::~Lease() { ++destroyed; }

Geo::Geo() = default;

Vec3 Geo::origin() const { return Vec3{1, 2, 3}; }

Triple Geo::triple() const { return Triple{1, 2, 3}; }

std::unique_ptr<Shape> Geo::make() const { return std::make_unique<Square>(); }

Shape& Geo::borrow() const { return const_cast<Square&>(kept_); }

long long Geo::spend(Token t) const { return t.id; }

long long Geo::rent(Lease l) const { return l.id; }

long long Geo::spend_plain(Token t) const { return t.id; }

long long Geo::rent_plain(Lease l) const { return l.id; }
