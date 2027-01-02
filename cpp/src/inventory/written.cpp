// inventory/written.cpp: the Inventory, written.
#include "inventory.h"

BadCount::BadCount(int copies)
  : std::runtime_error("bad count " + std::to_string(copies)) {}

Inventory::Inventory() = default;

void Inventory::add(const std::string& title, int copies) {
  if (copies <= 0) throw BadCount(copies);
  copies_[title] += copies;
}

int Inventory::available(const std::string& title) const {
  auto it = copies_.find(title);
  return it == copies_.end() ? 0 : it->second;
}

bool Inventory::take(const std::string& title) {
  auto it = copies_.find(title);
  if (it == copies_.end() || it->second == 0) return false;
  --it->second;
  return true;
}

void Inventory::put_back(const std::string& title) { ++copies_[title]; }

void Inventory::remove(const std::string& title) { copies_.erase(title); }
