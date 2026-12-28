// Geo as RWF-API: define leaves it: its constructor written, the rest not yet;
// Vec3 and Triple, whose functions read the state Geo would return, not yet
// either; the shapes, tokens and leases written.

#include "geo.h"

#include <Replay.hpp>

double Vec3::norm2() const { replay_not_implemented(); }

long long Triple::sum() const { replay_not_implemented(); }

Shape::~Shape() = default;

int Shape::id() const { return 7; }

int Square::sides() const { return 4; }

int Token::destroyed = 0;

Token::~Token() { ++destroyed; }

int Lease::copies = 0;
int Lease::destroyed = 0;

Lease::Lease(long long v) : id(v) {}

Lease::Lease(const Lease& other) : id(other.id) { ++copies; }

Lease::~Lease() { ++destroyed; }

Geo::Geo() = default;

Vec3 Geo::origin() const { replay_not_implemented(); }

Triple Geo::triple() const { replay_not_implemented(); }

std::unique_ptr<Shape> Geo::make() const { replay_not_implemented(); }

Shape& Geo::borrow() const { replay_not_implemented(); }

long long Geo::spend(Token) const { replay_not_implemented(); }

long long Geo::rent(Lease) const { replay_not_implemented(); }

long long Geo::spend_plain(Token t) const { return t.id; }  // never hooked: written, to compare with

long long Geo::rent_plain(Lease l) const { return l.id; }
