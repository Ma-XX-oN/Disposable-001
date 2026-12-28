// Kinds as RWF-API: define leaves it: the constructor written, the rest not yet.

#include "kinds.h"

#include <Replay.hpp>

Kinds::Kinds() = default;

long long Kinds::sum(unsigned char, short, unsigned, long, unsigned long long) const { replay_not_implemented(); }

double Kinds::scale(float, long double) const { replay_not_implemented(); }

char Kinds::next(char) const { replay_not_implemented(); }

char32_t Kinds::wide(char32_t) const { replay_not_implemented(); }

std::size_t Kinds::length(const char*) const { replay_not_implemented(); }

const char* Kinds::label() const { replay_not_implemented(); }

std::string_view Kinds::first(std::string_view) const { replay_not_implemented(); }

rt::string_view Kinds::tag(rt::string_view) const { replay_not_implemented(); }

int Kinds::total(std::array<int, 3>) const { replay_not_implemented(); }

std::array<int, 3> Kinds::triple(int) const { replay_not_implemented(); }

std::pair<int, std::string> Kinds::entry(int) const { replay_not_implemented(); }

std::tuple<int, double, std::string> Kinds::parts() const { replay_not_implemented(); }

std::set<int> Kinds::unique(const std::vector<int>&) const { replay_not_implemented(); }

std::map<std::string, int> Kinds::counts(const std::vector<std::string>&) const { replay_not_implemented(); }

std::map<int, std::string> Kinds::names() const { replay_not_implemented(); }

std::unordered_map<std::string, int> Kinds::sizes() const { replay_not_implemented(); }

std::optional<int> Kinds::find(int) const { replay_not_implemented(); }

std::size_t Kinds::count(const std::vector<int>&) const { replay_not_implemented(); }

Meters Kinds::lengthen(Meters) const { replay_not_implemented(); }

int Kinds::check(int) const { replay_not_implemented(); }

Opaque Kinds::opaque() const { replay_not_implemented(); }

Color Kinds::paint(Color) const { replay_not_implemented(); }

std::string Kinds::prefix(const char*, std::size_t) const { replay_not_implemented(); }

int Kinds::small() const { replay_not_implemented(); }

void Kinds::grow(std::vector<int>&) const { replay_not_implemented(); }

Meters Kinds::longest(const std::vector<Meters>&) const { replay_not_implemented(); }

bool Kinds::precise(long double) const { replay_not_implemented(); }

void Kinds::advance(const char*&) const { replay_not_implemented(); }

Named Kinds::name_of(const char*) const { replay_not_implemented(); }

std::size_t Kinds::name_length(const Named&) const { replay_not_implemented(); }

std::size_t Kinds::lengths(const std::vector<Named>&) const { replay_not_implemented(); }

bool within_limit(int value) { return value < 10; }  // not part of Kinds: written
