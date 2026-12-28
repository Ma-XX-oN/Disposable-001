// Functions shared between Replay's own C++ files (not used by generated code).

#pragma once

#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include "replay_detail.hpp"

namespace replay {

/** symbols.cpp: an identifier such as "Array::get(int) const" for the function holding `address`, or "". */
std::string function_at(void* address);
/** symbols.cpp: a stack frame for `address`: function, and file and line when available. */
Json frame_at(void* address);
/** symbols.cpp: a demangled or undecorated name in the recording's identifier form. */
std::string normalize_signature(const std::string& name);
/** symbols.cpp: the main module's functions, by identifier (several entries may share one). */
std::vector<std::pair<std::string, void*>> module_functions();
/** symbols.cpp: report the function starting at `start` by its identifier in the generated map. */
void name_function(const void* start, const std::string& id);
/**
 * symbols.cpp: the normalized symbol name of constructor `id`, its parameters
 * spelt as the compiler spells them, from `function_pointer`, the typeid of a
 * function pointer type taking those parameters.
 */
std::string constructor_symbol(const std::string& id, const std::type_info& function_pointer);
/**
 * symbols.cpp: the normalized symbol name of member function `id`, as for a
 * constructor, with " const" when `is_const`; a virtual function is found by
 * it too, since its pointer to member doesn't hold its code's address.
 */
std::string method_symbol(const std::string& id, const std::type_info& function_pointer, bool is_const);

/** intercept.cpp: install every hook in the map; returns "" or what failed. */
std::string install_hooks(const SymbolMap& map);
/** intercept.cpp: frames of the code that made the intercepted call now running. */
Json caller_frames();

}  // namespace replay
