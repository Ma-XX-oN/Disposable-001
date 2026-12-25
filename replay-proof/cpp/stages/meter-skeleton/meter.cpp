// Meter as RWF-API: define leaves it: the constructor written, the rest not yet.

#include "meter.h"

#include <Replay.hpp>

Meter::Meter(const std::vector<int>& readings) : readings_(readings) {}

std::vector<int> Meter::values() const { replay_not_implemented(); }

double Meter::mean() const { replay_not_implemented(); }

double Meter::limit() const { replay_not_implemented(); }

double Meter::ratio() const { replay_not_implemented(); }

int Meter::span(const std::vector<int>&) const { replay_not_implemented(); }
