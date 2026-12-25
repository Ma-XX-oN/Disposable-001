// Depot as RWF-API: define leaves it: the constructor written, the rest not yet.

#include "depot.h"

#include <Replay.hpp>

Depot::Depot() : shared_(std::make_shared<Connection>("shared")), main_("main") {}

void Depot::give_back(Connection) { replay_not_implemented(); }

int Depot::spares() const { replay_not_implemented(); }

std::unique_ptr<Connection> Depot::make(const std::string&) { replay_not_implemented(); }

std::shared_ptr<Connection> Depot::share() { replay_not_implemented(); }

Connection* Depot::find(const std::string&) { replay_not_implemented(); }

Connection Depot::take_open() { replay_not_implemented(); }
