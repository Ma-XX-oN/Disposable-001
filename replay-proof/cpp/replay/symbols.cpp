// Function names for addresses, in the recording's identifier form, such as
// "Array::get(int) const": the not-implemented signal's function and the
// frames of a failure.  A function in the generated map is reported by its
// identifier there, the recording's own spelling; any other by its demangled
// name.  Windows reads the executable's PDB through a DbgHelp session of
// Replay's own; MinGW reads the executable's own COFF symbol table, which GNU
// ld and lld keep and DbgHelp doesn't read, and the C++ ABI's demangler;
// Linux and macOS use dladdr() and the demangler (the build exports the
// executable's symbols).
//
// A demangled name spells library types out, such as
// std::__cxx11::basic_string<char, ...> for std::string, so a constructor's
// symbol is found by its parameter types as the compiler spells them: from
// typeid of a function pointer type with those parameters, decoded by the
// same demangler.

#include <cstdio>
#include <map>
#include <string>
#include <typeinfo>

#include "replay_internal.h"

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#else
#include <dlfcn.h>
#endif
#if !defined(_WIN32) || defined(__GNUC__)  // GCC's and Clang's names, MinGW's too, are Itanium-mangled
#include <cxxabi.h>

#include <cstdlib>
#define REPLAY_ITANIUM_NAMES 1
#endif
#if defined(_WIN32) && defined(__GNUC__)  // MinGW
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#define REPLAY_COFF_SYMBOLS 1
#endif

namespace replay {

namespace {

void replace_all(std::string& s, const std::string& from, const std::string& to) {
  for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
}

/** GCC's ABI tags, such as [abi:cxx11] on a function returning std::string: not part of its name in the source. */
void strip_abi_tags(std::string& s) {
  for (size_t p = s.find("[abi:"); p != std::string::npos; p = s.find("[abi:", p)) {
    size_t end = s.find(']', p);
    if (end == std::string::npos) break;
    s.erase(p, end - p + 1);
  }
}

/** The generated map's functions, by start address. */
std::map<const void*, std::string>& known() {
  static std::map<const void*, std::string> functions;
  return functions;
}

std::string hex(void* address) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%p", address);
  return buf;
}

#ifdef REPLAY_ITANIUM_NAMES
std::string demangle(const char* mangled) {
  std::string name = mangled;
  size_t z = name.find_first_not_of('_');
  if (z != std::string::npos && z > 1 && name[z] == 'Z') name = name.substr(z - 1);  // Mach-O's extra underscore
  int status = 0;
  char* d = ::abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);  // cxxabi.h's, not replay::abi
  if (status != 0 || !d) return name;
  std::string out = d;
  std::free(d);
  return out;
}
#endif

#ifdef REPLAY_COFF_SYMBOLS
/** A function in the executable's COFF symbol table: where it starts, and its Itanium name. */
struct CoffFunction {
  std::uintptr_t start;
  std::string name;
};

/**
 * MinGW: the executable's functions, from its own COFF symbol table, sorted
 * by address, with their Itanium names, parameters and all. DbgHelp finds
 * GCC's functions only through CodeView, which GCC 15 and 16 can't write for
 * code using an enum with no enumerators, such as an aligned new's
 * std::align_val_t; the COFF table needs no debug information at all.
 */
const std::vector<CoffFunction>& coff_functions() {
  static std::vector<CoffFunction> functions;
  static bool read = false;
  if (read) return functions;
  read = true;
  HMODULE exe = GetModuleHandleW(nullptr);
  char path[MAX_PATH];
  GetModuleFileNameA(exe, path, MAX_PATH);
  std::ifstream f(path, std::ios::binary);
  std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < sizeof(IMAGE_DOS_HEADER)) return functions;
  auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b.data());
  auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(b.data() + dos->e_lfanew);
  const IMAGE_FILE_HEADER& fh = nt->FileHeader;
  if (fh.PointerToSymbolTable == 0 || fh.NumberOfSymbols == 0) return functions;
  auto sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(reinterpret_cast<const char*>(&nt->OptionalHeader) +
                                                                fh.SizeOfOptionalHeader);
  const char* table = b.data() + fh.PointerToSymbolTable;
  const char* strings = table + fh.NumberOfSymbols * IMAGE_SIZEOF_SYMBOL;
  for (DWORD i = 0; i < fh.NumberOfSymbols; ++i) {
    auto s = reinterpret_cast<const IMAGE_SYMBOL*>(table + i * IMAGE_SIZEOF_SYMBOL);
    bool function = (s->Type & 0x30) == 0x20;  // its derived type is "function"
    if (function && s->SectionNumber > 0 && s->SectionNumber <= fh.NumberOfSections &&
        (s->StorageClass == IMAGE_SYM_CLASS_EXTERNAL || s->StorageClass == IMAGE_SYM_CLASS_STATIC)) {
      std::string name = s->N.Name.Short ? std::string(reinterpret_cast<const char*>(s->N.ShortName),
                                                       strnlen(reinterpret_cast<const char*>(s->N.ShortName), 8))
                                         : std::string(strings + s->N.Name.Long);
      functions.push_back({reinterpret_cast<std::uintptr_t>(exe) + sections[s->SectionNumber - 1].VirtualAddress +
                               s->Value,
                           name});
    }
    i += s->NumberOfAuxSymbols;
  }
  std::sort(functions.begin(), functions.end(),
            [](const CoffFunction& a, const CoffFunction& b) { return a.start < b.start; });
  return functions;
}

/** The COFF function an address is in: the last one starting at or before it, or none. */
const CoffFunction* coff_function_at(const void* address) {
  const std::vector<CoffFunction>& fs = coff_functions();
  auto it = std::upper_bound(fs.begin(), fs.end(), reinterpret_cast<std::uintptr_t>(address),
                             [](std::uintptr_t a, const CoffFunction& f) { return a < f.start; });
  return it == fs.begin() ? nullptr : &*(it - 1);
}
#endif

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
#ifdef REPLAY_ITANIUM_NAMES
  if (decorated[0] == '_' && decorated[1] == 'Z') return demangle(decorated);  // MinGW
#endif
  return decorated;
}

#ifndef REPLAY_COFF_SYMBOLS
BOOL CALLBACK on_symbol(PSYMBOL_INFO info, ULONG, PVOID out) {
  auto* functions = static_cast<std::vector<std::pair<std::string, void*>>*>(out);
  std::string name(info->Name, info->NameLen);
  functions->push_back({normalize_signature(undecorate(name.c_str())),
                        reinterpret_cast<void*>(static_cast<ULONG_PTR>(info->Address))});
  return TRUE;
}
#endif
#endif

/**
 * MSVC names a class template's constructor and destructor with the
 * template's arguments again, Box<int>::Box<int>(int); the identifier, and
 * Itanium's demangler, write Box<int>::Box(int). Drops the second list.
 */
void drop_constructor_arguments(std::string& s) {
  size_t open = std::string::npos;  // the parameter list's: the last parentheses at the top level
  int depth = 0;
  for (size_t i = s.size(); i-- > 0;) {
    if (s[i] == ')') {
      ++depth;
    } else if (s[i] == '(' && --depth == 0) {
      open = i;
      break;
    }
  }
  if (open == std::string::npos) return;
  size_t sep = std::string::npos, outer = std::string::npos;  // the name's last two "::", outside <...>
  int angle = 0;
  for (size_t i = 0; i + 1 < open; ++i) {
    if (s[i] == '<') {
      ++angle;
    } else if (s[i] == '>') {
      --angle;
    } else if (angle == 0 && s[i] == ':' && s[i + 1] == ':') {
      outer = sep;
      sep = i;
    }
  }
  if (sep == std::string::npos) return;
  std::string last = s.substr(sep + 2, open - sep - 2);
  size_t lt = last.find('<');
  if (lt == std::string::npos) return;
  std::string cls = s.substr(outer == std::string::npos ? 0 : outer + 2, sep - (outer == std::string::npos ? 0 : outer + 2));
  std::string base = last.substr(0, lt);
  if ((base[0] == '~' ? base.substr(1) : base) != cls.substr(0, cls.find('<'))) return;
  s = s.substr(0, sep + 2) + base + s.substr(open);
}

}  // namespace

std::string normalize_signature(const std::string& name) {
  std::string s = name;
  strip_abi_tags(s);
  drop_constructor_arguments(s);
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

void name_function(const void* start, const std::string& id) { known()[start] = id; }

std::string function_at(void* address) {
#ifdef REPLAY_COFF_SYMBOLS
  if (const CoffFunction* f = coff_function_at(address)) {
    auto it = known().find(reinterpret_cast<const void*>(f->start));
    if (it != known().end()) return it->second;
    return normalize_signature(demangle(f->name.c_str()));
  }
#endif
#ifdef _WIN32
  HANDLE h = session();
  if (!h) return "";
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 1024];
  auto* info = reinterpret_cast<SYMBOL_INFO*>(buf);
  info->SizeOfStruct = sizeof(SYMBOL_INFO);
  info->MaxNameLen = 1024;
  DWORD64 displacement = 0;
  if (!SymFromAddr(h, reinterpret_cast<DWORD64>(address), &displacement, info)) return "";
  auto it = known().find(reinterpret_cast<const void*>(static_cast<ULONG_PTR>(info->Address)));
  if (it != known().end()) return it->second;
  return normalize_signature(undecorate(info->Name));
#else
  Dl_info info;
  if (!dladdr(address, &info) || !info.dli_sname) return "";
  auto it = known().find(info.dli_saddr);
  if (it != known().end()) return it->second;
  return normalize_signature(demangle(info.dli_sname));
#endif
}

namespace {

/** The parameters of a function pointer type, from its typeid, spelt as the compiler spells them. */
std::string params_of(const std::type_info& function_pointer) {
#ifdef REPLAY_ITANIUM_NAMES
  std::string type = demangle(function_pointer.name());
#else
  std::string type = function_pointer.name();  // already readable with MSVC
#endif
  size_t open = type.find(")(");  // "void (*)(<parameters>)"
  std::string params = open == std::string::npos ? "" : type.substr(open + 2);
  if (!params.empty() && params.back() == ')') params.pop_back();
  if (params == "void") params = "";
  return params;
}

}  // namespace

std::string constructor_symbol(const std::string& id, const std::type_info& function_pointer) {
  return normalize_signature(id.substr(0, id.find('(')) + "(" + params_of(function_pointer) + ")");
}

std::string method_symbol(const std::string& id, const std::type_info& function_pointer, bool is_const) {
  // The name is all before the parameter list: the last parentheses, after
  // any " const", which may close parentheses of their own, as in
  // C::operator()(int).
  std::string name = id;
  const std::string suffix = " const";
  if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
    name.resize(name.size() - suffix.size());
  int depth = 0;
  for (size_t i = name.size(); i-- > 0;) {
    if (name[i] == ')') {
      ++depth;
    } else if (name[i] == '(' && --depth == 0) {
      name.resize(i);
      break;
    }
  }
  return normalize_signature(name + "(" + params_of(function_pointer) + ")" + (is_const ? " const" : ""));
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
#if defined(REPLAY_COFF_SYMBOLS)
  for (const CoffFunction& f : coff_functions())
    functions.push_back({normalize_signature(demangle(f.name.c_str())), reinterpret_cast<void*>(f.start)});
#elif defined(_WIN32)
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
