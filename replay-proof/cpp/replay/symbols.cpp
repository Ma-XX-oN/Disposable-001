// Function names for addresses, in the recording's identifier form, such as
// "Array::get(int) const": the not-implemented signal's function and the
// frames of a failure.  Windows reads the executable's PDB through a DbgHelp
// session of Replay's own; Linux and macOS use dladdr() and the C++ ABI's
// demangler (the build exports the executable's symbols).

#include <cstdio>
#include <string>

#include "replay_internal.h"

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#else
#include <cxxabi.h>
#include <dlfcn.h>

#include <cstdlib>
#endif

namespace replay {

namespace {

void replace_all(std::string& s, const std::string& from, const std::string& to) {
  for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
}

std::string hex(void* address) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%p", address);
  return buf;
}

#ifdef _WIN32
/** Replay's own DbgHelp session on the executable, separate from frida-gum's. */
HANDLE session() {
  static HANDLE handle = nullptr;
  if (handle) return handle;
  HANDLE h = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(0x7E1A));
  SymSetOptions(SYMOPT_PUBLICS_ONLY | SYMOPT_FAIL_CRITICAL_ERRORS);
  if (!SymInitialize(h, nullptr, FALSE)) return nullptr;
  HMODULE exe = GetModuleHandleW(nullptr);
  char path[MAX_PATH];
  GetModuleFileNameA(exe, path, MAX_PATH);
  auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
  auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const char*>(exe) + dos->e_lfanew);
  if (!SymLoadModuleEx(h, nullptr, path, nullptr, reinterpret_cast<DWORD64>(exe), nt->OptionalHeader.SizeOfImage,
                       nullptr, 0))
    return nullptr;
  handle = h;
  return handle;
}

std::string undecorate(const char* decorated) {
  char buf[1024];
  const DWORD flags = UNDNAME_NO_ACCESS_SPECIFIERS | UNDNAME_NO_FUNCTION_RETURNS | UNDNAME_NO_MS_KEYWORDS |
                      UNDNAME_NO_ALLOCATION_MODEL | UNDNAME_NO_ALLOCATION_LANGUAGE | UNDNAME_NO_MS_THISTYPE |
                      UNDNAME_NO_MEMBER_TYPE;
  if (decorated[0] == '?' && UnDecorateSymbolName(decorated, buf, sizeof buf, flags)) return buf;
  return decorated;
}

BOOL CALLBACK on_symbol(PSYMBOL_INFO info, ULONG, PVOID out) {
  auto* functions = static_cast<std::vector<std::pair<std::string, void*>>*>(out);
  std::string name(info->Name, info->NameLen);
  functions->push_back({normalize_signature(undecorate(name.c_str())),
                        reinterpret_cast<void*>(static_cast<ULONG_PTR>(info->Address))});
  return TRUE;
}
#else
std::string demangle(const char* mangled) {
  std::string name = mangled;
  size_t z = name.find_first_not_of('_');
  if (z != std::string::npos && z > 1 && name[z] == 'Z') name = name.substr(z - 1);  // Mach-O's extra underscore
  int status = 0;
  char* d = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
  if (status != 0 || !d) return name;
  std::string out = d;
  std::free(d);
  return out;
}
#endif

}  // namespace

std::string normalize_signature(const std::string& name) {
  std::string s = name;
  for (const char* word : {"public: ", "private: ", "protected: ", "virtual ", "static ", "__cdecl ", "__thiscall ",
                           " __ptr64", "__ptr64"})
    replace_all(s, word, "");
  replace_all(s, "(void)", "()");
  replace_all(s, ")const", ") const");
  replace_all(s, ", ", ",");
  replace_all(s, ",", ", ");
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

std::string function_at(void* address) {
#ifdef _WIN32
  HANDLE h = session();
  if (!h) return "";
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 1024];
  auto* info = reinterpret_cast<SYMBOL_INFO*>(buf);
  info->SizeOfStruct = sizeof(SYMBOL_INFO);
  info->MaxNameLen = 1024;
  DWORD64 displacement = 0;
  if (!SymFromAddr(h, reinterpret_cast<DWORD64>(address), &displacement, info)) return "";
  return normalize_signature(undecorate(info->Name));
#else
  Dl_info info;
  if (!dladdr(address, &info) || !info.dli_sname) return "";
  return normalize_signature(demangle(info.dli_sname));
#endif
}

Json frame_at(void* address) {
  Json f = Json::object();
  std::string fn = function_at(address);
  if (!fn.empty()) f.set("function", fn);
  f.set("address", hex(address));
  return f;
}

std::vector<std::pair<std::string, void*>> module_functions() {
  std::vector<std::pair<std::string, void*>> functions;
#ifdef _WIN32
  HANDLE h = session();
  if (h) SymEnumSymbols(h, reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr)), "*", on_symbol, &functions);
#endif
  return functions;  // Linux and macOS: intercept.cpp enumerates through frida-gum
}

#ifndef _WIN32
/** Demangled and normalized, for intercept.cpp's frida-gum enumeration. */
std::string identifier_of(const char* mangled) { return normalize_signature(demangle(mangled)); }
#endif

}  // namespace replay
