// inventory/skeleton.cpp: the Inventory as a skeleton: only its constructors are written.
#include <Replay.hpp>

#include "inventory.h"

BadCount::BadCount(int copies)
  : std::runtime_error("bad count " + std::to_string(copies)) {}

Inventory::Inventory() = default;

void Inventory::add(const std::string&, int) { replay_not_implemented(); }

int Inventory::available(const std::string&) const { replay_not_implemented(); }

bool Inventory::take(const std::string&) { replay_not_implemented(); }

void Inventory::put_back(const std::string&) { replay_not_implemented(); }

void Inventory::remove(const std::string&) { replay_not_implemented(); }
