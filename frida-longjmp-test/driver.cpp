// Driver for the "not implemented, without C++ exceptions" test.
//
// Loads the code under test (a shared library whose Array functions are
// skeletons), replaces Array's functions with frida-gum hooks that call the
// real function under setjmp(), and points the library's replay_handler at a
// function that longjmp()s back to the innermost hook.  A skeleton's call to
// replay_not_implemented() then returns control to its hook, which plays the
// call back; a written function returns normally and runs for real.  A signal
// with no hook in between reaches the harness's own setjmp(): unimplemented
// at the surface.
//
// Usage: driver <library-path>

#include "frida-gum.h"

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#else
#include <dlfcn.h>
#endif

namespace {

// ---- Symbols ------------------------------------------------------------------

struct Sym {
  std::string name;
  gpointer address;
};
std::vector<Sym> syms;
GumAddress mod_lo = 0, mod_hi = 0;

void add(const std::string& name, gpointer address) {
  GumAddress a = GUM_ADDRESS(address);
  if (a >= mod_lo && a < mod_hi && !name.empty()) syms.push_back({name, address});
}
gboolean on_symbol(const GumSymbolDetails* d, gpointer) {
  if (d->name) add(d->name, GSIZE_TO_POINTER(d->address));
  return TRUE;
}
gboolean on_export(const GumExportDetails* d, gpointer) {
  if (d->name) add(d->name, GSIZE_TO_POINTER(d->address));
  return TRUE;
}

#ifdef _WIN32
std::vector<Sym>* dbg_out = nullptr;

BOOL CALLBACK on_dbg_symbol(PSYMBOL_INFO info, ULONG, PVOID) {
  dbg_out->push_back({std::string(info->Name, info->NameLen),
                      reinterpret_cast<gpointer>(static_cast<ULONG_PTR>(info->Address))});
  return TRUE;
}

/** The PDB's public symbols, under their decorated names. */
void dbghelp_publics(const char* path, HMODULE base, DWORD size, std::vector<Sym>& out) {
  HANDLE h = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(0x5EED));
  DWORD old = SymGetOptions();
  SymSetOptions(SYMOPT_PUBLICS_ONLY | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
  if (SymInitialize(h, nullptr, FALSE)) {
    DWORD64 b = SymLoadModuleEx(h, nullptr, path, nullptr, reinterpret_cast<DWORD64>(base), size, nullptr, 0);
    dbg_out = &out;
    if (b) SymEnumSymbols(h, b, "*", on_dbg_symbol, nullptr);
    SymCleanup(h);
  }
  SymSetOptions(old);
}

/** The PE file's own COFF symbol table, which MinGW GCC's linker keeps and
 *  DbgHelp doesn't read. */
void coff_symbols(const char* path, HMODULE loaded, std::vector<Sym>& out) {
  std::ifstream f(path, std::ios::binary);
  std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < sizeof(IMAGE_DOS_HEADER)) return;
  auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b.data());
  auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(b.data() + dos->e_lfanew);
  const IMAGE_FILE_HEADER& fh = nt->FileHeader;
  if (fh.PointerToSymbolTable == 0 || fh.NumberOfSymbols == 0) return;
  auto sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(
      reinterpret_cast<const char*>(&nt->OptionalHeader) + fh.SizeOfOptionalHeader);
  const char* table = b.data() + fh.PointerToSymbolTable;
  const char* strings = table + fh.NumberOfSymbols * IMAGE_SIZEOF_SYMBOL;
  for (DWORD i = 0; i < fh.NumberOfSymbols; ++i) {
    auto s = reinterpret_cast<const IMAGE_SYMBOL*>(table + i * IMAGE_SIZEOF_SYMBOL);
    std::string name = s->N.Name.Short
                           ? std::string(reinterpret_cast<const char*>(s->N.ShortName),
                                         strnlen(reinterpret_cast<const char*>(s->N.ShortName), 8))
                           : std::string(strings + s->N.Name.Long);
    if (s->SectionNumber > 0 && s->SectionNumber <= fh.NumberOfSections &&
        (s->StorageClass == IMAGE_SYM_CLASS_EXTERNAL || s->StorageClass == IMAGE_SYM_CLASS_STATIC) &&
        name.rfind("_Z", 0) == 0) {
      DWORD rva = sections[s->SectionNumber - 1].VirtualAddress + s->Value;
      out.push_back({name, reinterpret_cast<guint8*>(loaded) + rva});
    }
    i += s->NumberOfAuxSymbols;
  }
}
#endif

/** An Itanium name with Mach-O's extra leading underscore, or DbgHelp's
 *  missing one, put back to "_Z...". */
std::string norm(std::string n) {
  size_t i = n.find_first_not_of('_');
  if (i != std::string::npos && i != 1 && n[i] == 'Z') n = "_" + n.substr(i);
  return n;
}

/** The address of the function whose Itanium or MSVC name starts so. */
gpointer find(const char* itanium, const char* msvc) {
  for (const Sym& s : syms) {
    std::string n = norm(s.name);
    if (n.rfind(itanium, 0) == 0 || n.rfind(msvc, 0) == 0) return s.address;
  }
  return nullptr;
}

// ---- The signal and the hooks -------------------------------------------------

struct Env {
  std::jmp_buf buf;
};
Env* envs[64];
int nenv = 0;

/** The library's replay_handler: back to the innermost hook or harness. */
void on_signal() {
  if (nenv == 0) {
    std::printf("  not-implemented signal with nothing to catch it\n");
    std::abort();
  }
  std::longjmp(envs[nenv - 1]->buf, 1);
}

enum Fn { SIZE, GET, SET, LABEL, CAPACITY, FILL, NFN };
const char* const kNames[NFN] = {"Array::size", "Array::get",      "Array::set",
                                 "Array::label", "Array::capacity", "Array::fill"};
int played[NFN], real[NFN];
bool set_passes_through = false;  // case_crossing: Array::set lets the signal past
bool callee_destroys = false;     // MSVC: the function called destroys a by-value argument
void (*tag_dtor)(void*) = nullptr;

int (*orig_size)(const void*);
int (*orig_get)(const void*, int);
void (*orig_set)(void*, int, int);
int (*orig_label)(const void*, void*);
int (*orig_capacity)(const void*);
void (*orig_fill)(void*, int);

// The recorded answers the played-back calls give.
const int kSize = 4, kGet = 9, kLabel = 3;

int hook_size(const void* self) {
  Env e;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    int r = orig_size(self);
    --nenv;
    ++real[SIZE];
    return r;
  }
  --nenv;
  ++played[SIZE];
  return kSize;
}

int hook_get(const void* self, int i) {
  Env e;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    int r = orig_get(self, i);
    --nenv;
    ++real[GET];
    return r;
  }
  --nenv;
  ++played[GET];
  return kGet;
}

void hook_set(void* self, int i, int v) {
  if (set_passes_through) {
    orig_set(self, i, v);
    ++real[SET];
    return;
  }
  Env e;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    orig_set(self, i, v);
    --nenv;
    ++real[SET];
    return;
  }
  --nenv;
  ++played[SET];
}

/** `tag` is the caller's copy of the by-value argument, passed by address in
 *  every ABI tested here; the hook forwards it rather than copying it. */
int hook_label(const void* self, void* tag) {
  Env e;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    int r = orig_label(self, tag);
    --nenv;
    ++real[LABEL];
    return r;
  }
  --nenv;
  ++played[LABEL];
  if (callee_destroys && tag_dtor) tag_dtor(tag);  // as the skipped function would have
  return kLabel;
}

int hook_capacity(const void* self) {
  Env e;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    int r = orig_capacity(self);
    --nenv;
    ++real[CAPACITY];
    return r;
  }
  --nenv;
  ++played[CAPACITY];
  return -1;
}

void hook_fill(void* self, int v) {  // lets calls and signals through
  ++real[FILL];
  orig_fill(self, v);
}

// ---- The harness --------------------------------------------------------------

struct Run {
  bool signalled;
  int value;
};

/** Calls a case as a top-level call, catching a signal no hook caught. */
Run run(int (*fn)(), bool restore) {
  Env e;
  GumInvocationState state;
  gum_interceptor_save(&state);
  volatile int base = nenv;
  envs[nenv++] = &e;
  if (setjmp(e.buf) == 0) {
    int v = fn();
    nenv = base;
    return {false, v};
  }
  nenv = base;
  if (restore) gum_interceptor_restore(&state);
  return {true, 0};
}

const char* replace_text(GumReplaceReturn r) {
  switch (r) {
    case GUM_REPLACE_OK: return "replaced";
    case GUM_REPLACE_INVALID_INSTRUCTION: return "INVALID INSTRUCTION";
    case GUM_REPLACE_WRONG_SIGNATURE: return "TOO SHORT";
    case GUM_REPLACE_ALREADY_REPLACED: return "ALREADY REPLACED";
    case GUM_REPLACE_POLICY_VIOLATION: return "POLICY VIOLATION";
    default: return "WRONG TYPE";
  }
}

std::string counts(const int* c) {
  std::string s;
  for (int i = 0; i < NFN; ++i) {
    if (c[i] == 0) continue;
    if (!s.empty()) s += ", ";
    s += std::string(kNames[i]) + " x" + std::to_string(c[i]);
  }
  return s.empty() ? "none" : s;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: driver <library>\n");
    return 2;
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // keep output up to a crash
  const char* path = argv[1];
  std::string base = path;
  size_t slash = base.find_last_of("/\\");
  if (slash != std::string::npos) base = base.substr(slash + 1);

#ifdef _WIN32
  LoadLibraryW(L"dbghelp.dll");  // frida-gum otherwise looks only next to itself
#endif
  gum_init_embedded();

#ifdef _WIN32
  HMODULE lib = LoadLibraryA(path);
  auto lookup = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(lib, n)); };
#else
  void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  auto lookup = [&](const char* n) { return dlsym(lib, n); };
#endif
  if (!lib) {
    std::printf("FAIL: cannot load %s\n", path);
    return 2;
  }
  GumModule* mod = gum_process_find_module_by_name(base.c_str());
  if (!mod) {
    std::printf("FAIL: frida-gum does not see %s\n", base.c_str());
    return 2;
  }
  const GumMemoryRange* range = gum_module_get_range(mod);
  mod_lo = range->base_address;
  mod_hi = range->base_address + range->size;
#ifdef _WIN32
  std::vector<Sym> found;
  dbghelp_publics(path, lib, static_cast<DWORD>(range->size), found);
  coff_symbols(path, lib, found);
  for (const Sym& s : found) add(s.name, s.address);
#else
  gum_module_enumerate_symbols(mod, on_symbol, nullptr);
#endif
  gum_module_enumerate_exports(mod, on_export, nullptr);

  auto handler = static_cast<void (**)()>(lookup("replay_handler"));
  auto tag_live = reinterpret_cast<int (*)()>(lookup("tag_live"));
  if (!handler || !tag_live) {
    std::printf("FAIL: replay_handler or tag_live not exported\n");
    return 2;
  }
  *handler = on_signal;

  struct Target {
    const char* itanium;
    const char* msvc;
    gpointer hook;
    gpointer* orig;
  };
  const Target targets[NFN] = {
      {"_ZNK5Array4sizeEv", "?size@Array@@", reinterpret_cast<gpointer>(&hook_size),
       reinterpret_cast<gpointer*>(&orig_size)},
      {"_ZNK5Array3getEi", "?get@Array@@", reinterpret_cast<gpointer>(&hook_get),
       reinterpret_cast<gpointer*>(&orig_get)},
      {"_ZN5Array3setEii", "?set@Array@@", reinterpret_cast<gpointer>(&hook_set),
       reinterpret_cast<gpointer*>(&orig_set)},
      {"_ZNK5Array5labelE3Tag", "?label@Array@@", reinterpret_cast<gpointer>(&hook_label),
       reinterpret_cast<gpointer*>(&orig_label)},
      {"_ZNK5Array8capacityEv", "?capacity@Array@@", reinterpret_cast<gpointer>(&hook_capacity),
       reinterpret_cast<gpointer*>(&orig_capacity)},
      {"_ZN5Array4fillEi", "?fill@Array@@", reinterpret_cast<gpointer>(&hook_fill),
       reinterpret_cast<gpointer*>(&orig_fill)},
  };
  GumInterceptor* interceptor = gum_interceptor_obtain();
  int problems = 0;
  std::printf("Hooks:\n");
  for (int i = 0; i < NFN; ++i) {
    gpointer fn = find(targets[i].itanium, targets[i].msvc);
    if (!fn) {
      std::printf("  %-16s NOT FOUND\n", kNames[i]);
      ++problems;
      continue;
    }
    GumReplaceReturn r = gum_interceptor_replace(interceptor, fn, targets[i].hook, targets[i].orig, nullptr);
    std::printf("  %-16s %s\n", kNames[i], replace_text(r));
    if (r != GUM_REPLACE_OK) ++problems;
  }
  callee_destroys = find("?label@Array@@", "?label@Array@@") != nullptr;  // an MSVC-built library
  tag_dtor = reinterpret_cast<void (*)(void*)>(find("_ZN3TagD1Ev", "??1Tag@@"));
  std::printf("By-value arguments destroyed by: %s\n", callee_destroys ? "the function called (MSVC)" : "the caller");
  if (problems) {
    std::printf("PROBLEMS: not every function could be hooked\n");
    return 1;
  }

  struct Case {
    const char* fn;
    const char* what;
    bool restore;          // restore frida-gum's invocation stack after a caught signal
    bool expect_signal;    // the signal reaches the harness
    int expected;          // the returned value, when there's no signal
    std::vector<int> played_expected, real_expected;  // per Fn
    bool observation = false;  // reported, not counted
  };
  const std::vector<Case> cases = {
      {"case_noexcept", "a noexcept skeleton, called from a noexcept function", true, false, 4,
       {1, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},
      {"case_get", "void skeletons, then one returning a value", true, false, 9,
       {0, 1, 2, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},
      {"case_label", "a skeleton taking a by-value argument with a destructor", true, false, 3,
       {0, 0, 0, 1, 0, 0}, {0, 0, 0, 0, 0, 0}},
      {"case_written", "a written function", true, false, 5,
       {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0}},
      {"case_surface", "a skeleton reached with no hook between it and the harness", true, true, 0,
       {0, 0, 1, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},
      {"case_crossing", "a signal passing two hooks, then frida-gum's stack restored", true, true, 0,
       {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 1}},
      {"case_loop", "1,000 played-back calls in a row", true, false, 1000,
       {0, 0, 1000, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},
      // Why the restore is needed: the entries a signal skips stay on
      // frida-gum's invocation stack unless restored.
      {"case_crossing", "the same, without restoring frida-gum's stack", false, true, 0,
       {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 1}, true},
      {"case_loop", "1,000 played-back calls after that", true, false, 1000,
       {0, 0, 1000, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, true},
      {"case_get", "and once more", true, false, 9,
       {0, 1, 2, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, true},
  };
  for (const Case& c : cases) {
    auto fn = reinterpret_cast<int (*)()>(lookup(c.fn));
    if (!fn) {
      std::printf("\n%s: not found\n", c.fn);
      ++problems;
      continue;
    }
    std::memset(played, 0, sizeof played);
    std::memset(real, 0, sizeof real);
    set_passes_through = std::strcmp(c.fn, "case_crossing") == 0;
    int live_before = tag_live();
    Run r = run(fn, c.restore);
    set_passes_through = false;
    bool ok = r.signalled == c.expect_signal && (r.signalled || r.value == c.expected) && nenv == 0 &&
              tag_live() == live_before;
    for (int i = 0; i < NFN; ++i) ok = ok && played[i] == c.played_expected[i] && real[i] == c.real_expected[i];
    std::printf("\n%s: %s\n", c.fn, c.what);
    if (r.signalled) {
      std::printf("  signal caught by the harness: unimplemented at the surface\n");
    } else {
      std::printf("  returned %d (expected %d)\n", r.value, c.expected);
    }
    std::printf("  played back: %s\n", counts(played).c_str());
    std::printf("  ran for real: %s\n", counts(real).c_str());
    std::printf("  live Tag objects: %d before, %d after\n", live_before, tag_live());
    if (c.observation) {
      std::printf("  %s (observation, not counted)\n", ok ? "as when restored" : "NOT as when restored");
    } else {
      std::printf("  %s\n", ok ? "OK" : "WRONG");
      if (!ok) ++problems;
    }
  }
  std::printf("\n%s (%d wrong)\n", problems == 0 ? "RAN OK" : "PROBLEMS", problems);
  return problems == 0 ? 0 : 1;
}
