// Driver for the "new T(...) or T(...)?" test.
//
// Loads the code under test (a shared library), attaches one listener to
// every operator new and one to every operator delete it can find, replaces
// the constructors of Array, Pooled and Wide (as Replay does for a
// played-back constructor), runs each case, and classifies every constructor
// call three ways:
//   R1  `this` is a pointer an operator new returned that nothing has
//       constructed into yet;
//   R2  R1, and the constructor was entered with the same stack pointer as
//       that operator new, i.e. both were called from the same stack frame;
//   R3  R2, and the call instruction just before the constructor's return
//       address calls the constructor itself, not a function that reached it
//       by a tail call.
// An allocation's kind (new, new[], nothrow, ...) is taken from the call
// instruction that made it, since frida-gum hooks a function that is only a
// jump (such as MSVC's operator new[]) at the jump's target.
//
// A function too short for frida-gum's patch is patched anyway
// (GUM_RELOCATION_FORCED) only when the bytes the patch would overwrite after
// its last instruction are alignment padding.
//
// Usage: driver <library-path>

#include "frida-gum.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#else
#include <cxxabi.h>
#include <dlfcn.h>
#endif

namespace {

#if defined(__aarch64__) || defined(_M_ARM64)
#define ARCH_ARM64 1
guint64 ctx_sp(GumCpuContext* c) { return c->sp; }
#else
#define ARCH_ARM64 0
guint64 ctx_sp(GumCpuContext* c) { return c->rsp; }
#endif

// ---- Naming -----------------------------------------------------------------

/** A named address in the code under test, for describing callers. */
struct Sym {
  std::string name;
  gpointer address;
};
std::vector<Sym> module_syms;
GumAddress mod_lo = 0, mod_hi = 0;

/** Readable form of a mangled name, for the report only. */
std::string pretty(const std::string& name) {
#ifdef _WIN32
  if (!name.empty() && name[0] == '?') {
    char buf[512];
    if (UnDecorateSymbolName(name.c_str(), buf, sizeof buf, UNDNAME_NAME_ONLY)) return buf;
  }
  return name;
#else
  std::string n = name;
  while (n.size() > 2 && n[0] == '_' && n[1] == '_') n.erase(0, 1);
  int status = 0;
  char* d = abi::__cxa_demangle(n.c_str(), nullptr, nullptr, &status);
  if (status != 0 || !d) return name;
  std::string r = d;
  std::free(d);
  return r;
#endif
}

/** "function+0xoffset" for an address in the code under test. */
std::string where(gpointer a) {
  GumAddress x = GUM_ADDRESS(a);
  if (x < mod_lo || x >= mod_hi) return "outside the library";
  const Sym* best = nullptr;
  for (const Sym& s : module_syms) {
    GumAddress sa = GUM_ADDRESS(s.address);
    if (sa <= x && (!best || sa > GUM_ADDRESS(best->address))) best = &s;
  }
  if (!best) return "?";
  char off[32];
  std::snprintf(off, sizeof off, "+0x%llx", static_cast<unsigned long long>(x - GUM_ADDRESS(best->address)));
  return pretty(best->name) + off;
}

// ---- Roles --------------------------------------------------------------------

enum Role { NONE, CTOR, NEW, DEL, GET };
struct RoleInfo {
  Role role;
  std::string what;  // constructor: type; new: its kind
};

/** What an Itanium or MSVC mangled name is, as far as this test cares. */
RoleInfo role_of(std::string n) {
  // Itanium names may come with extra leading underscores (Mach-O) or one
  // fewer (DbgHelp on an export); normalise to "_Z...".
  if (!n.empty() && (n[0] == '_' || n[0] == 'Z')) {
    size_t i = n.find_first_not_of('_');
    if (i != std::string::npos && n[i] == 'Z') n = "_" + n.substr(i);
  }
  static const char* types[] = {"Array", "Pooled", "Wide"};
  for (const char* t : types) {
    std::string it = "_ZN" + std::to_string(std::strlen(t)) + t;
    if (n.rfind(it + "C1E", 0) == 0 || n.rfind(it + "C2E", 0) == 0) return {CTOR, t};
    if (n.rfind(std::string("??0") + t + "@@", 0) == 0) return {CTOR, t};
  }
  if (n == "_ZNK5Array3getEv" || n == "?get@Array@@QEBAHXZ") return {GET, "Array::get"};
  if (n.rfind("_ZN6PoolednwE", 0) == 0 || n.rfind("??2Pooled@@", 0) == 0) return {NEW, "Pooled::new"};
  if (n.rfind("_ZN6PooleddlE", 0) == 0 || n.rfind("??3Pooled@@", 0) == 0) return {DEL, "Pooled::delete"};
  // Itanium global operator new: _Znw / _Zna, then the size_t code (m or y).
  if ((n.rfind("_Znw", 0) == 0 || n.rfind("_Zna", 0) == 0) && n.size() >= 5) {
    std::string kind = n[3] == 'w' ? "new" : "new[]";
    std::string rest = n.substr(5);
    if (rest.empty()) return {NEW, kind};
    if (rest == "RKSt9nothrow_t") return {NEW, kind + "(nothrow)"};
    if (rest == "St11align_val_t") return {NEW, kind + "(align)"};
    if (rest == "St11align_val_tRKSt9nothrow_t") return {NEW, kind + "(align,nothrow)"};
    if (rest.rfind("Pv", 0) == 0) return {NEW, kind + "(placement)"};
    return {NEW, kind + "(" + rest + ")"};
  }
  if (n.rfind("_Zdl", 0) == 0 || n.rfind("_Zda", 0) == 0) return {DEL, "delete"};
  // MSVC global operator new: ??2@ (new) and ??_U@ (new[]).
  bool scalar = n.rfind("??2@YAPEAX_K", 0) == 0, array = n.rfind("??_U@YAPEAX_K", 0) == 0;
  if (scalar || array) {
    std::string kind = scalar ? "new" : "new[]";
    std::string rest = n.substr(scalar ? 12 : 13);
    if (rest == "@Z") return {NEW, kind};
    if (rest == "AEBUnothrow_t@std@@@Z") return {NEW, kind + "(nothrow)"};
    if (rest == "W4align_val_t@std@@@Z") return {NEW, kind + "(align)"};
    if (rest == "W4align_val_t@std@@AEBUnothrow_t@std@@@Z") return {NEW, kind + "(align,nothrow)"};
    if (rest == "PEAX@Z") return {NEW, kind + "(placement)"};
    return {NEW, kind + "(" + rest + ")"};
  }
  if (n.rfind("??3@", 0) == 0 || n.rfind("??_V@", 0) == 0) return {DEL, "delete"};
  return {NONE, ""};
}

struct Found {
  std::string name;
  gpointer address;
  RoleInfo info;
  std::string entry;  // a jump at its entry, read before anything is hooked
};
std::vector<Found> found;

/** Records a symbol: for naming if it's in the library, and as a hook target
 *  if it plays a role.  Other modules contribute only operator new and
 *  delete. */
void consider(const std::string& name, gpointer address, bool in_library) {
  if (in_library) {
    GumAddress a = GUM_ADDRESS(address);
    if (a < mod_lo || a >= mod_hi) return;
    if (!name.empty()) module_syms.push_back({name, address});
  }
  RoleInfo ri = role_of(name);
  if (ri.role == NONE || (!in_library && (ri.role == CTOR || ri.role == GET))) return;
  for (const Found& f : found) {
    if (f.address == address && f.info.role == ri.role) return;  // aliases
  }
  found.push_back({name, address, ri, ""});
}

gboolean on_lib_symbol(const GumSymbolDetails* d, gpointer) {
  if (d->name) consider(d->name, GSIZE_TO_POINTER(d->address), true);
  return TRUE;
}
gboolean on_lib_export(const GumExportDetails* d, gpointer) {
  if (d->name) consider(d->name, GSIZE_TO_POINTER(d->address), true);
  return TRUE;
}
gboolean on_runtime_export(const GumExportDetails* d, gpointer) {
  if (d->name) consider(d->name, GSIZE_TO_POINTER(d->address), false);
  return TRUE;
}

/** Scans C++ runtime libraries loaded in the process for operator new and
 *  delete (where the code under test gets them when not statically linked). */
gboolean on_module(GumModule* m, gpointer) {
  std::string name = gum_module_get_name(m);
  for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  for (const char* lib : {"libstdc++", "libc++", "vcruntime", "msvcp", "ucrtbase"}) {
    if (name.find(lib) != std::string::npos) {
      gum_module_enumerate_exports(m, on_runtime_export, nullptr);
      break;
    }
  }
  return TRUE;
}

#ifdef _WIN32
std::vector<Sym>* dbg_out = nullptr;

BOOL CALLBACK on_dbg_symbol(PSYMBOL_INFO info, ULONG, PVOID) {
  dbg_out->push_back({std::string(info->Name, info->NameLen),
                      reinterpret_cast<gpointer>(static_cast<ULONG_PTR>(info->Address))});
  return TRUE;
}

/** The PDB's public symbols, under their decorated names, from a DbgHelp
 *  session of our own (frida-gum's undecorates and drops the parameters,
 *  which can't tell operator new's overloads apart). */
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

/** The PE file's own COFF symbol table, which MinGW's linker keeps and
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
    bool is_function = (s->Type >> 4) == IMAGE_SYM_DTYPE_FUNCTION;
    if (s->SectionNumber > 0 && s->SectionNumber <= fh.NumberOfSections &&
        (s->StorageClass == IMAGE_SYM_CLASS_EXTERNAL || s->StorageClass == IMAGE_SYM_CLASS_STATIC) &&
        (is_function || name.rfind("_Z", 0) == 0 || name.rfind("case_", 0) == 0)) {
      DWORD rva = sections[s->SectionNumber - 1].VirtualAddress + s->Value;
      out.push_back({name, reinterpret_cast<guint8*>(loaded) + rva});
    }
    i += s->NumberOfAuxSymbols;
  }
}
#endif

// ---- Machine code -------------------------------------------------------------

/** The target of the call instruction that ends just before `ret`. */
gpointer call_target(gpointer ret, const char** how) {
  guint8* r = static_cast<guint8*>(ret);
#if ARCH_ARM64
  guint32 insn;
  std::memcpy(&insn, r - 4, 4);
  if ((insn & 0xFC000000u) == 0x94000000u) {
    gint32 imm = static_cast<gint32>(insn << 6) >> 6;
    *how = "bl";
    return r - 4 + static_cast<gint64>(imm) * 4;
  }
  if ((insn & 0xFFFFFC1Fu) == 0xD63F0000u) {
    *how = "blr (indirect)";
    return nullptr;
  }
  *how = "not a call";
  return nullptr;
#else
  gint32 rel;
  if (r[-5] == 0xE8) {
    std::memcpy(&rel, r - 4, 4);
    *how = "call rel32";
    return r + rel;
  }
  if (r[-6] == 0xFF && r[-5] == 0x15) {
    std::memcpy(&rel, r - 4, 4);
    gpointer slot;
    std::memcpy(&slot, r + rel, sizeof slot);
    *how = "call [rip+disp]";
    return slot;
  }
  *how = "indirect";
  return nullptr;
#endif
}

/** One step through an indirect import stub (PE import thunk, ELF PLT,
 *  Mach-O stub), or nullptr if `t` isn't one.  With `direct`, also through a
 *  direct jump, as frida-gum does at a function's entry; a direct jump is
 *  otherwise a tail call, not a stub. */
gpointer through_thunk(gpointer t, bool direct) {
  guint8* c = static_cast<guint8*>(t);
#if ARCH_ARM64
  guint32 w[3];
  std::memcpy(w, c, sizeof w);
  // adrp x16, page ; ldr x16, [x16, #off] ; br x16
  if ((w[0] & 0x9F00001Fu) == 0x90000010u && (w[1] & 0xFFC003FFu) == 0xF9400210u && w[2] == 0xD61F0200u) {
    gint64 imm = (static_cast<gint64>((w[0] >> 5) & 0x7FFFF) << 2) | ((w[0] >> 29) & 3);
    imm = (imm << 43) >> 43;  // sign-extend 21 bits
    guint64 page = (GUM_ADDRESS(c) & ~static_cast<guint64>(0xFFF)) + (static_cast<guint64>(imm) << 12);
    guint64 off = ((w[1] >> 10) & 0xFFF) * 8;
    gpointer next;
    std::memcpy(&next, reinterpret_cast<void*>(page + off), sizeof next);
    return next;
  }
  if (direct && (w[0] & 0xFC000000u) == 0x14000000u) {  // b imm26
    gint32 imm = static_cast<gint32>(w[0] << 6) >> 6;
    return c + static_cast<gint64>(imm) * 4;
  }
  return nullptr;
#else
  gint32 rel;
  gpointer next;
  if (c[0] == 0xF3 && c[1] == 0x0F && c[2] == 0x1E && c[3] == 0xFA) c += 4;  // endbr64
  if (direct && c[0] == 0xE9) {
    std::memcpy(&rel, c + 1, 4);
    return c + 5 + rel;
  }
  if (direct && c[0] == 0xEB) {
    return c + 2 + static_cast<gint8>(c[1]);
  }
  if (c[0] == 0xFF && c[1] == 0x25) {
    std::memcpy(&rel, c + 2, 4);
    std::memcpy(&next, c + 6 + rel, sizeof next);
    return next;
  }
  if (c[0] == 0xF2 && c[1] == 0xFF && c[2] == 0x25) {  // bnd jmp
    std::memcpy(&rel, c + 3, 4);
    std::memcpy(&next, c + 7 + rel, sizeof next);
    return next;
  }
  return nullptr;
#endif
}

/** Whether patching `need` bytes at `fn` would overwrite only the function's
 *  own instructions and the int3/nop alignment padding after its `ret`. */
bool only_padding_after(gpointer fn, size_t need) {
#if ARCH_ARM64
  (void)fn;
  (void)need;
  return false;
#else
  csh cs;
  if (cs_open(CS_ARCH_X86, CS_MODE_64, &cs) != CS_ERR_OK) return false;
  cs_insn* insn = cs_malloc(cs);
  const uint8_t* p = static_cast<const uint8_t*>(fn);
  size_t size = need + 16;
  uint64_t addr = GUM_ADDRESS(fn);
  size_t off = 0;
  bool ended = false, ok = true;
  while (off < need && cs_disasm_iter(cs, &p, &size, &addr, insn)) {
    if (ended && insn->id != X86_INS_INT3 && insn->id != X86_INS_NOP) {
      ok = false;
      break;
    }
    if (insn->id == X86_INS_RET) ended = true;
    off += insn->size;
  }
  cs_free(insn, 1);
  cs_close(&cs);
  return ok && ended && off >= need;
#endif
}

/** Describes a jump at a function's entry, which frida-gum follows. */
std::string entry_jump(gpointer fn) {
  gpointer t = through_thunk(fn, true);
  if (!t) return "";
  return "  [entry is a jump to " + where(t) + "; frida-gum hooks that instead]";
}

// ---- Events -------------------------------------------------------------------

struct Event {
  Role kind;
  std::string what;  // new: its kind; constructor: type
  gpointer ptr;      // new: returned; delete: freed; constructor: this
  gsize size;        // new
  guint64 sp;        // new, constructor: stack pointer on entry
  gpointer ret;      // new, constructor: return address
  bool live, consumed;  // new
  int match;            // constructor: matched new event or -1
  bool r1, r2, r3;      // constructor
  gpointer target;      // constructor: decoded call target
  const char* how;      // constructor: how the call was decoded
  std::string cls;      // constructor: new, new[], placement or plain
};
std::vector<Event> events;
bool recording = false;
GumThreadId main_thread = 0;

bool active() { return recording && gum_process_get_current_thread_id() == main_thread; }

/** The kind of operator new a caller called, from its call instruction. */
std::string new_kind_called_from(gpointer ret) {
  const char* how;
  gpointer t = call_target(ret, &how);
  for (int step = 0; step < 4 && t; ++step) {
    for (const Found& f : found) {
      if (f.info.role == NEW && f.address == t) return f.info.what;
    }
    t = through_thunk(t, false);
  }
  return std::string("? (") + how + ")";
}

struct NewData {
  gsize size;
  guint64 sp;
  gpointer ret;
};

void on_new_enter(GumInvocationContext* ic, gpointer) {
  if (!active()) return;
  NewData* d = GUM_IC_GET_INVOCATION_DATA(ic, NewData);
  d->size = GPOINTER_TO_SIZE(gum_invocation_context_get_nth_argument(ic, 0));
  d->sp = ctx_sp(ic->cpu_context);
  d->ret = gum_invocation_context_get_return_address(ic);
}

void on_new_leave(GumInvocationContext* ic, gpointer) {
  if (!active()) return;
  NewData* d = GUM_IC_GET_INVOCATION_DATA(ic, NewData);
  recording = false;  // the bookkeeping below may itself allocate
  Event e{};
  e.kind = NEW;
  e.what = new_kind_called_from(d->ret);
  e.ptr = gum_invocation_context_get_return_value(ic);
  e.size = d->size;
  e.sp = d->sp;
  e.ret = d->ret;
  e.live = true;
  e.match = -1;
  events.push_back(e);
  recording = true;
}

void on_delete_enter(GumInvocationContext* ic, gpointer) {
  if (!active()) return;
  gpointer p = gum_invocation_context_get_nth_argument(ic, 0);
  recording = false;
  for (int i = static_cast<int>(events.size()) - 1; i >= 0; --i) {
    if (events[i].kind == NEW && events[i].live && events[i].ptr == p) {
      events[i].live = false;
      break;
    }
  }
  Event e{};
  e.kind = DEL;
  e.what = "delete";
  e.ptr = p;
  e.match = -1;
  events.push_back(e);
  recording = true;
}

// ---- Constructor replacements --------------------------------------------------

using CtorFn = void* (*)(void*, int);  // MSVC returns `this`; Itanium returns nothing
constexpr int kSlots = 12;
CtorFn orig_ctor[kSlots];
const char* slot_type[kSlots];
gpointer slot_addr[kSlots];
int nslots = 0;

bool is_ctor_of(gpointer a, const char* type) {
  for (int k = 0; k < nslots; ++k) {
    if (slot_addr[k] == a && std::strcmp(slot_type[k], type) == 0) return true;
  }
  return false;
}

/** Whether a call target is, or leads through thunks to, a constructor of
 *  `type`. */
bool reaches_ctor(gpointer t, const char* type) {
  for (int step = 0; step < 4 && t; ++step) {
    if (is_ctor_of(t, type)) return true;
    t = through_thunk(t, false);
  }
  return false;
}

void on_ctor(int k, void* self) {
  if (!active()) return;
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  recording = false;
  Event e{};
  e.kind = CTOR;
  e.what = slot_type[k];
  e.ptr = self;
  e.ret = ic ? gum_invocation_context_get_return_address(ic) : nullptr;
  e.sp = (ic && ic->cpu_context) ? ctx_sp(ic->cpu_context) : 0;
  e.match = -1;
  for (int i = static_cast<int>(events.size()) - 1; i >= 0; --i) {
    if (events[i].kind == NEW && events[i].live && !events[i].consumed && events[i].ptr == self) {
      e.match = i;
      break;
    }
  }
  e.how = "";
  e.target = e.ret ? call_target(e.ret, &e.how) : nullptr;
  e.r1 = e.match >= 0;
  e.r2 = e.r1 && e.sp != 0 && events[e.match].sp == e.sp;
  e.r3 = e.r2 && reaches_ctor(e.target, slot_type[k]);
  if (e.r1) events[e.match].consumed = true;
  // Classification: R3, named by the kind of operator new that was called;
  // or a later element of an array new made from the same frame.
  e.cls = "plain";
  if (e.r3) {
    const std::string& kind = events[e.match].what;
    e.cls = kind.find("placement") != std::string::npos ? "placement"
            : kind.rfind("new[]", 0) == 0               ? "new[]"
                                                        : "new";
  } else if (!e.r1 && reaches_ctor(e.target, slot_type[k])) {
    for (int i = static_cast<int>(events.size()) - 1; i >= 0; --i) {
      const Event& a = events[i];
      if (a.kind == NEW && a.live && a.what.rfind("new[]", 0) == 0 && a.sp == e.sp &&
          GUM_ADDRESS(a.ptr) < GUM_ADDRESS(self) && GUM_ADDRESS(self) < GUM_ADDRESS(a.ptr) + a.size) {
        e.cls = "new[]";
        break;
      }
    }
  }
  events.push_back(e);
  recording = true;
}

// Constructions in progress on this thread.  A hooked constructor called by a
// hooked constructor of the same type on the same object is the
// complete-object constructor (C1) calling the base-object one (C2), as
// Clang does on macOS: one construction, reported once.
thread_local void* constructing[16];
thread_local const char* constructing_type[16];
thread_local int depth = 0;

template <int K>
void* hook_ctor(void* self, int n) {
  bool nested = depth > 0 && depth <= 16 && constructing[depth - 1] == self &&
                std::strcmp(constructing_type[depth - 1], slot_type[K]) == 0;
  if (!nested) on_ctor(K, self);
  if (depth < 16) {
    constructing[depth] = self;
    constructing_type[depth] = slot_type[K];
  }
  ++depth;
  void* result = orig_ctor[K](self, n);
  --depth;
  return result;
}

template <int... K>
constexpr std::array<gpointer, sizeof...(K)> make_hooks(std::integer_sequence<int, K...>) {
  return {reinterpret_cast<gpointer>(&hook_ctor<K>)...};
}

using GetFn = int (*)(const void*);
GetFn orig_get = nullptr;
int get_calls = 0;

int hook_get(const void* self) {
  if (active()) ++get_calls;
  return orig_get(self);
}

const char* attach_text(GumAttachReturn r) {
  switch (r) {
    case GUM_ATTACH_OK: return "attached";
    case GUM_ATTACH_INVALID_INSTRUCTION: return "INVALID INSTRUCTION";
    case GUM_ATTACH_WRONG_SIGNATURE: return "TOO SHORT";
    case GUM_ATTACH_ALREADY_ATTACHED: return "same code as one above";
    case GUM_ATTACH_POLICY_VIOLATION: return "POLICY VIOLATION";
    default: return "WRONG TYPE";
  }
}

const char* replace_text(GumReplaceReturn r) {
  switch (r) {
    case GUM_REPLACE_OK: return "replaced";
    case GUM_REPLACE_INVALID_INSTRUCTION: return "INVALID INSTRUCTION";
    case GUM_REPLACE_WRONG_SIGNATURE: return "TOO SHORT";
    case GUM_REPLACE_ALREADY_REPLACED: return "same code as one above";
    case GUM_REPLACE_POLICY_VIOLATION: return "POLICY VIOLATION";
    default: return "WRONG TYPE";
  }
}

// ---- Cases --------------------------------------------------------------------

struct Case {
  const char* fn;
  int expected;
  std::vector<const char*> truth;  // per hooked constructor call, in order
};

const Case kCases[] = {
    {"case_plain_local", 1, {"plain"}},
    {"case_new_expr", 2, {"new"}},
    {"case_member_local", 3, {"plain"}},
    {"case_member_new", 4, {"plain"}},
    {"case_base_new", 5, {"plain"}},
    {"case_array_new", 13, {"new[]", "new[]"}},
    {"case_placement", 8, {"placement"}},
    {"case_nothrow_new", 9, {"new"}},
    {"case_make_unique", 10, {"new"}},
    {"case_make_shared", 11, {"placement"}},
    {"case_vector_emplace", 12, {"placement"}},
    {"case_class_new", 13, {"new"}},
    {"case_aligned_new", 14, {"new"}},
    {"case_new_allocating_arg", 25, {"plain", "new"}},
    {"case_getter", 32, {"plain"}},
    {"case_returned_new", 15, {"new"}},
};

const char* yn(bool b) { return b ? "new  " : "plain"; }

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
  main_thread = gum_process_get_current_thread_id();

#ifdef _WIN32
  HMODULE lib = LoadLibraryA(path);
  auto lookup = [&](const char* n) { return reinterpret_cast<int (*)()>(GetProcAddress(lib, n)); };
#else
  void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  auto lookup = [&](const char* n) { return reinterpret_cast<int (*)()>(dlsym(lib, n)); };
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

  // Symbols: the library's own, then the C++ runtime's exports.
#ifdef _WIN32
  std::vector<Sym> syms;
  dbghelp_publics(path, lib, static_cast<DWORD>(range->size), syms);
  coff_symbols(path, lib, syms);
  for (const Sym& s : syms) consider(s.name, s.address, true);
  gum_module_enumerate_exports(mod, on_lib_export, nullptr);
#else
  gum_module_enumerate_symbols(mod, on_lib_symbol, nullptr);
  gum_module_enumerate_exports(mod, on_lib_export, nullptr);
#endif
  gum_process_enumerate_modules(on_module, nullptr);
  std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
    return a.info.role != b.info.role ? a.info.role < b.info.role : a.info.what < b.info.what;
  });

  // Read every entry before anything is patched.
  for (Found& f : found) f.entry = entry_jump(f.address);

  // Hooks: replace the constructors and the getter, attach to operator new
  // and delete.
  static const auto hooks = make_hooks(std::make_integer_sequence<int, kSlots>{});
  GumInterceptor* interceptor = gum_interceptor_obtain();
  GumInvocationListener* new_listener = gum_make_call_listener(on_new_enter, on_new_leave, nullptr, nullptr);
  GumInvocationListener* delete_listener = gum_make_call_listener(on_delete_enter, nullptr, nullptr, nullptr);
  int replace_failures = 0;
  bool get_hooked = false;
  auto replace = [&](const Found& f, gpointer hook, gpointer* orig, std::string& result) {
    GumReplaceReturn r = gum_interceptor_replace(interceptor, f.address, hook, orig, nullptr);
    result = replace_text(r);
    if (r == GUM_REPLACE_WRONG_SIGNATURE) {
      if (only_padding_after(f.address, 16)) {
        GumReplaceOptions opts{};
        opts.instrumentation.relocation_policy = GUM_RELOCATION_FORCED;
        r = gum_interceptor_replace(interceptor, f.address, hook, orig, &opts);
        result += std::string(", then forced over padding: ") + replace_text(r);
      } else {
        result += ", not only padding after it: left unhooked";
      }
    }
    if (r != GUM_REPLACE_OK && r != GUM_REPLACE_ALREADY_REPLACED) ++replace_failures;
    return r == GUM_REPLACE_OK || r == GUM_REPLACE_ALREADY_REPLACED;
  };
  std::printf("Hook targets:\n");
  for (const Found& f : found) {
    const char* role = f.info.role == CTOR  ? "constructor"
                       : f.info.role == GET ? "getter"
                       : f.info.role == NEW ? "operator new"
                                            : "operator delete";
    bool in_lib = GUM_ADDRESS(f.address) >= mod_lo && GUM_ADDRESS(f.address) < mod_hi;
    std::string result;
    if (f.info.role == CTOR) {
      if (nslots == kSlots) break;
      slot_type[nslots] = (new std::string(f.info.what))->c_str();
      slot_addr[nslots] = f.address;
      replace(f, hooks[nslots], reinterpret_cast<gpointer*>(&orig_ctor[nslots]), result);
      ++nslots;
    } else if (f.info.role == GET) {
      get_hooked = replace(f, reinterpret_cast<gpointer>(&hook_get), reinterpret_cast<gpointer*>(&orig_get), result);
    } else {
      GumInvocationListener* l = f.info.role == NEW ? new_listener : delete_listener;
      GumAttachReturn r = gum_interceptor_attach(interceptor, f.address, l, nullptr);
      result = attach_text(r);
      if (r == GUM_ATTACH_WRONG_SIGNATURE) {
        if (only_padding_after(f.address, 16)) {
          GumAttachOptions opts{};
          opts.instrumentation.relocation_policy = GUM_RELOCATION_FORCED;
          r = gum_interceptor_attach(interceptor, f.address, l, &opts);
          result += std::string(", then forced over padding: ") + attach_text(r);
        } else {
          result += ", not only padding after it: left unhooked";
        }
      }
    }
    std::printf("  %-15s %-20s %-45s %s%s%s\n", role, f.info.what.c_str(), f.name.c_str(), result.c_str(),
                in_lib ? "" : "  [runtime library]", f.entry.c_str());
  }

  // Run.
  int wrong[3] = {0, 0, 0}, judged = 0, problems = 0, classified = 0;
  std::vector<std::string> misclassified;
  for (const Case& c : kCases) {
    auto fn = lookup(c.fn);
    if (!fn) {
      std::printf("\n%s: not found\n", c.fn);
      ++problems;
      continue;
    }
    events.clear();
    events.reserve(256);
    get_calls = 0;
    recording = true;
    int got = fn();
    recording = false;
    std::printf("\n%s returned %d (expected %d)%s\n", c.fn, got, c.expected, got == c.expected ? "" : "  WRONG");
    if (got != c.expected) ++problems;
    if (std::strcmp(c.fn, "case_getter") == 0) {
      // The source calls get() twice; an optimiser that knows get() has no
      // side effects may call it once. Reported, not counted as a problem.
      std::printf("  Array::get hooked: %s, calls seen: %d (the source makes 2)\n", get_hooked ? "yes" : "no",
                  get_calls);
    }
    size_t nctor = 0;
    for (size_t i = 0; i < events.size(); ++i) {
      const Event& e = events[i];
      if (e.kind == NEW) {
        std::printf("  #%-2zu %-20s size %-3zu -> %p  from %s  sp %llx\n", i, e.what.c_str(),
                    static_cast<size_t>(e.size), e.ptr, where(e.ret).c_str(), static_cast<unsigned long long>(e.sp));
      } else if (e.kind == DEL) {
        std::printf("  #%-2zu %-20s %p\n", i, e.what.c_str(), e.ptr);
      } else {
        const char* truth = nctor < c.truth.size() ? c.truth[nctor] : "?";
        ++nctor;
        std::printf("  #%-2zu %-20s this %p  from %s  sp %llx\n", i, (e.what + " ctor").c_str(), e.ptr,
                    where(e.ret).c_str(), static_cast<unsigned long long>(e.sp));
        std::printf("       this = #%s, same sp: %s, %s -> %s\n",
                    e.match >= 0 ? std::to_string(e.match).c_str() : "none", e.r2 ? "yes" : (e.r1 ? "no" : "-"),
                    e.how, e.target ? where(e.target).c_str() : "?");
        bool right = e.cls == truth;
        std::printf("       R1 %s R2 %s R3 %s  classified: %-9s truth: %-9s%s\n", yn(e.r1), yn(e.r2), yn(e.r3),
                    e.cls.c_str(), truth, right ? "" : "  MISCLASSIFIED");
        bool is_new = std::strcmp(truth, "new") == 0, is_plain = std::strcmp(truth, "plain") == 0;
        if (is_new || is_plain) {
          ++judged;
          wrong[0] += e.r1 != is_new;
          wrong[1] += e.r2 != is_new;
          wrong[2] += e.r3 != is_new;
        }
        ++classified;
        if (!right) misclassified.push_back(std::string(c.fn) + ": " + e.cls + ", truth " + truth);
      }
    }
    if (nctor != c.truth.size()) {
      std::printf("  expected %zu constructor calls, saw %zu\n", c.truth.size(), nctor);
      ++problems;
    }
  }

  std::printf("\nSummary over %d constructor calls that are plainly new or not:\n", judged);
  std::printf("  R1 (pointer only)              wrong %d\n", wrong[0]);
  std::printf("  R2 (pointer + same frame)      wrong %d\n", wrong[1]);
  std::printf("  R3 (+ call targets the ctor)   wrong %d\n", wrong[2]);
  std::printf("Classification (new, new[], placement, plain) of all %d constructor calls: %zu wrong\n", classified,
              misclassified.size());
  for (const std::string& s : misclassified) std::printf("  %s\n", s.c_str());
  std::printf("%s (functions left unhooked %d, wrong returns or call counts %d)\n",
              replace_failures == 0 && problems == 0 ? "RAN OK" : "PROBLEMS", replace_failures, problems);
  return replace_failures == 0 && problems == 0 ? 0 : 1;
}
