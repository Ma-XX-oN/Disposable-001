// The implementation view's interception (REPLAY.md "Playback"): frida-gum
// trampolines on every function the generated map marks as hooked. Free
// functions are found by their pointer; member functions, whose pointer to
// member holds no code address when they're virtual, and constructors, which
// have no address, by their identifier among the executable's symbols.

#include <cstring>
#include <string>
#include <vector>

#include "frida-gum.h"
#include "replay_gum.hpp"
#include "replay_internal.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace replay {

#ifndef _WIN32
std::string identifier_of(const char* mangled);  // symbols.cpp
#endif

namespace {

const char* replace_text(GumReplaceReturn r) {
  switch (r) {
    case GUM_REPLACE_OK: return "ok";
    case GUM_REPLACE_WRONG_SIGNATURE: return "too short to patch";
    case GUM_REPLACE_ALREADY_REPLACED: return "already replaced";
    case GUM_REPLACE_POLICY_VIOLATION: return "policy violation (the OS refused to patch code)";
    case GUM_REPLACE_WRONG_TYPE: return "wrong type";
    default: return "unknown";
  }
}

#ifndef _WIN32
/**
 * Whether a symbol is defined in the module that lists it. A Mach-O
 * executable's symbol table also lists what it imports, such as the C++
 * runtime's operator new, at address 0.
 */
bool defined_here(const GumSymbolDetails* d) {
  return d->address != 0 && d->type != GUM_SYMBOL_UNDEFINED && d->type != GUM_SYMBOL_PREBOUND_UNDEFINED;
}
#endif

/** Addresses of the executable's functions with this identifier. */
std::vector<void*> functions_named(const std::string& id) {
  std::vector<void*> found;
#ifdef _WIN32
  for (const auto& f : module_functions())
    if (f.first == id) found.push_back(f.second);
#else
  struct Search {
    const std::string* id;
    std::vector<void*>* found;
  } search{&id, &found};
  gum_module_enumerate_symbols(
      gum_process_get_main_module(),
      [](const GumSymbolDetails* d, gpointer data) -> gboolean {
        auto* s = static_cast<Search*>(data);
        if (d->name && defined_here(d) && identifier_of(d->name) == *s->id) {
          void* a = GSIZE_TO_POINTER(d->address);
          bool seen = false;
          for (void* f : *s->found) seen = seen || f == a;
          if (!seen) s->found->push_back(a);
        }
        return TRUE;
      },
      &search);
#endif
  return found;
}

// ---- `new T(...)`, `new T[n]` or a plain construction? (REPLAY.md "Constructions in calls") ----
// An operator new's first argument, as the call arrived (first_arg), is the size it's asked for.

/** The target of the call instruction that ends at `ret`, or null if it's indirect. */
gpointer call_target(gpointer ret) {
  guint8* r = static_cast<guint8*>(ret);
#if defined(__aarch64__) || defined(_M_ARM64)
  guint32 insn;
  std::memcpy(&insn, r - 4, 4);
  if ((insn & 0xFC000000u) == 0x94000000u) {  // bl imm26
    gint32 imm = static_cast<gint32>(insn << 6) >> 6;
    return r - 4 + static_cast<gint64>(imm) * 4;
  }
  return nullptr;
#else
  gint32 rel;
  if (r[-5] == 0xE8) {  // call rel32
    std::memcpy(&rel, r - 4, 4);
    return r + rel;
  }
  if (r[-6] == 0xFF && r[-5] == 0x15) {  // call [rip+disp32], an import
    std::memcpy(&rel, r - 4, 4);
    gpointer slot;
    std::memcpy(&slot, r + rel, sizeof slot);
    return slot;
  }
  return nullptr;
#endif
}

/** One step through an indirect import stub (PE import thunk, ELF PLT, Mach-O stub), or null. */
gpointer through_stub(gpointer t) {
  guint8* c = static_cast<guint8*>(t);
#if defined(__aarch64__) || defined(_M_ARM64)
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
  return nullptr;
#else
  gint32 rel;
  gpointer next;
  if (c[0] == 0xF3 && c[1] == 0x0F && c[2] == 0x1E && c[3] == 0xFA) c += 4;  // endbr64
  if (c[0] == 0xFF && c[1] == 0x25) {  // jmp [rip+disp32]
    std::memcpy(&rel, c + 2, 4);
    std::memcpy(&next, c + 6 + rel, sizeof next);
    return next;
  }
  if (c[0] == 0xF2 && c[1] == 0xFF && c[2] == 0x25) {  // bnd jmp [rip+disp32]
    std::memcpy(&rel, c + 3, 4);
    std::memcpy(&next, c + 7 + rel, sizeof next);
    return next;
  }
  return nullptr;
#endif
}

// Every operator new is attached to: the global ones, `new`, `new[]`,
// nothrow and aligned, and every class's own. Each allocation's pointer, size
// and kind, and the stack pointer its operator new was entered with, are kept
// in a ring that the listener fills without allocating, since its own
// allocations would reach it again. The kind comes from the call instruction
// that made the allocation, since frida-gum hooks an operator new that is
// only a jump (as MSVC's operator new[] can be) at the jump's target.

constexpr int kNew = 1, kNewArray = 2;

struct NewFunction {
  void* fn;
  int kind;  // kNew or kNewArray
};
std::vector<NewFunction> new_functions;  // filled before anything is hooked

struct Allocation {
  const void* ptr;
  guint64 size;
  guint64 sp;
  int kind;
  bool used;  // a `new`: something was constructed into it
};
constexpr std::size_t kAllocations = 256;
Allocation allocations[kAllocations];
std::size_t next_allocation = 0;

struct Entered {
  guint64 sp, size;
  int kind;
};
Entered entered[64];
int new_depth = 0;

/** The kind of the operator new the call instruction ending at `ret` calls: kNew when it's no other. */
int new_kind_of_call(gpointer ret) {
  gpointer t = call_target(ret);
  for (int step = 0; step < 4 && t; ++step) {
    for (const NewFunction& f : new_functions)
      if (f.fn == t) return f.kind;
    t = through_stub(t);
  }
  return kNew;
}

void on_new_enter(GumInvocationContext* ic, gpointer) {
  if (new_depth < 64)
    entered[new_depth] = {sp_of(ic->cpu_context), first_arg(ic->cpu_context),
                          new_kind_of_call(gum_invocation_context_get_return_address(ic))};
  ++new_depth;
}

void on_new_leave(GumInvocationContext* ic, gpointer) {
  if (new_depth == 0) return;
  --new_depth;
  if (new_depth >= 64) return;
  const Entered& e = entered[new_depth];
  allocations[next_allocation % kAllocations] = {gum_invocation_context_get_return_value(ic), e.size, e.sp, e.kind,
                                                 false};
  ++next_allocation;
}

#if defined(_MSC_VER)
// MSVC constructs the elements of a `new T[n]` it default-initialises in its
// runtime's vector constructor iterator, which is given the elements and the
// constructor, and calls the constructor from a frame of its own. Each call
// to an iterator under way is kept here: the stack pointer it was entered
// with, as for an operator new, the elements, and the constructor.
struct VectorCtor {
  guint64 sp;
  const unsigned char* start;
  guint64 size;  // of all the elements
  gpointer ctor;
};
VectorCtor vector_ctors[16];
int vector_depth = 0;

void on_vector_enter(GumInvocationContext* ic, gpointer) {
  const GumCpuContext* c = ic->cpu_context;
  // (void* elements, size_t size, size_t count, constructor[, destructor])
#if defined(_M_ARM64)
  guint64 start = c->x[0], size = c->x[1], count = c->x[2], ctor = c->x[3];
#else
  guint64 start = c->rcx, size = c->rdx, count = c->r8, ctor = c->r9;
#endif
  if (vector_depth < 16)
    vector_ctors[vector_depth] = {sp_of(c), reinterpret_cast<const unsigned char*>(start), size * count,
                                  GSIZE_TO_POINTER(ctor)};
  ++vector_depth;
}

void on_vector_leave(GumInvocationContext*, gpointer) {
  if (vector_depth > 0) --vector_depth;
}
#endif

/** The kind of operator new a function's identifier names, or 0: placement new isn't an allocation. */
int new_kind_named(const std::string& id) {
  std::size_t at = id.rfind("operator new");
  if (at == std::string::npos || (at > 0 && (at < 2 || id.compare(at - 2, 2, "::") != 0))) return 0;
  if (id.find("void*") != std::string::npos || id.find("void *") != std::string::npos) return 0;  // placement
  return id.compare(at, 15, "operator new[](") == 0 ? kNewArray : id.compare(at, 13, "operator new(") == 0 ? kNew : 0;
}

/** Every operator new in the process: global ones, the executable's own or the C++ runtime's, and every class's own. */
std::vector<NewFunction> operator_news() {
  std::vector<NewFunction> found;
  auto add = [&](void* a, int kind) {
    for (const NewFunction& f : found)
      if (f.fn == a) return;
    found.push_back({a, kind});
  };
#if defined(_MSC_VER)
  // The executable's functions by DbgHelp's names: the C runtime's operator
  // new among them, since the build links the runtime statically (/MT).
  for (const auto& f : module_functions())
    if (int kind = new_kind_named(f.first)) add(f.second, kind);
#else
  using Add = decltype(add);
  struct Search {
    Add* found;  // the function that adds one
  } search{&add};
  gum_process_enumerate_modules(
      [](GumModule* m, gpointer data) -> gboolean {
        gum_module_enumerate_exports(
            m,
            [](const GumExportDetails* d, gpointer data) -> gboolean {
              // Global ones by their Itanium names (Mach-O's have an extra
              // underscore): _Znw for `new`, _Zna for `new[]`, then the size
              // type and, for nothrow and aligned ones, more; `Pv` after the
              // size type is placement new.
              std::string n = d->name ? d->name : "";
              std::size_t i = n.find_first_not_of('_');
              if (i != std::string::npos && i > 0 && n.size() > i + 3 && n.compare(i, 2, "Zn") == 0 &&
                  (n[i + 2] == 'w' || n[i + 2] == 'a') && n.compare(i + 4, 2, "Pv") != 0)
                (*static_cast<Search*>(data)->found)(GSIZE_TO_POINTER(d->address),
                                                     n[i + 2] == 'w' ? kNew : kNewArray);
              return TRUE;
            },
            data);
        return TRUE;
      },
      &search);
#ifdef _WIN32
  // MinGW: classes' own, and global ones the executable defines itself, from
  // its COFF symbol table (symbols.cpp); the C++ runtime's are a DLL's
  // exports, found above.
  for (const auto& f : module_functions())
    if (int kind = new_kind_named(f.first)) add(f.second, kind);
#else
  gum_module_enumerate_symbols(  // classes' own, and global ones the executable defines itself
      gum_process_get_main_module(),
      [](const GumSymbolDetails* d, gpointer data) -> gboolean {
        if (d->name && defined_here(d))
          if (int kind = new_kind_named(identifier_of(d->name)))
            (*static_cast<Search*>(data)->found)(GSIZE_TO_POINTER(d->address), kind);
        return TRUE;
      },
      &search);
#endif
#endif
  return found;
}

}  // namespace

std::string install_hooks(const SymbolMap& map) {
#ifdef _WIN32
  // frida-gum loads dbghelp.dll from its own module's folder unless one is
  // already loaded, and never falls back to the system's copy.
  LoadLibraryW(L"dbghelp.dll");
#endif
  gum_init_embedded();
  GumInterceptor* interceptor = gum_interceptor_obtain();
  std::string failures;
  std::vector<void*> done;  // two functions returning one type share its assignment hooks
  bool wants_new = false;   // the recording names a `new T::T(...)`
  gum_interceptor_begin_transaction(interceptor);
  for (const Entry& e : map.entries) {
    if (!e.hooked) continue;
    if (!e.ctor) {
      void* target = e.target;
      if (!e.free && e.params) {  // a member function the recording names: by its symbol, virtual or not
        std::string symbol = method_symbol(e.id, *e.params, e.method_const);
        std::vector<void*> found = functions_named(symbol);
        if (found.size() != 1) {
          failures += e.id + ": found " + std::to_string(found.size()) + " function symbols named " + symbol + "; ";
          continue;
        }
        target = found[0];
        name_function(target, e.id);
      }
      bool seen = false;
      for (void* t : done) seen = seen || t == target;
      if (seen) continue;
      done.push_back(target);
      GumReplaceReturn r = gum_interceptor_replace(interceptor, target, e.replacement, e.original, nullptr);
      if (r != GUM_REPLACE_OK) failures += e.id + ": " + replace_text(r) + "; ";
      continue;
    }
    std::string symbol = constructor_symbol(e.id, *e.params);
    std::vector<void*> variants = functions_named(symbol);
    if (variants.empty() && e.optional) continue;
    if (variants.empty() || variants.size() > e.ctor_hooks.size()) {
      failures += e.id + ": found " + std::to_string(variants.size()) + " constructor symbols named " + symbol + "; ";
      continue;
    }
    if (!e.new_id.empty() || !e.new_array_id.empty()) wants_new = true;
    for (size_t k = 0; k < variants.size(); ++k) {
      name_function(variants[k], e.id);
      if (e.ctor_hooks[k].target) *e.ctor_hooks[k].target = variants[k];
      GumReplaceReturn r = gum_interceptor_replace(interceptor, variants[k], e.ctor_hooks[k].replacement,
                                                   e.ctor_hooks[k].original, nullptr);
      // One Itanium variant can be a bare branch to the other; frida-gum
      // follows it to the variant already hooked.
      if (r != GUM_REPLACE_OK && r != GUM_REPLACE_ALREADY_REPLACED) failures += e.id + ": " + replace_text(r) + "; ";
    }
  }
  if (wants_new) {
    new_functions = operator_news();  // before attaching, so a jump at an entry is read as it was
    if (new_functions.empty()) failures += "no operator new found to tell a new expression by; ";
    GumInvocationListener* listener = gum_make_call_listener(on_new_enter, on_new_leave, nullptr, nullptr);
    // Attaching twice to one function, as when one operator new is a jump to
    // another, is refused, and does no harm.
    for (const NewFunction& f : new_functions) gum_interceptor_attach(interceptor, f.fn, listener, nullptr);
#if defined(_MSC_VER)
    GumInvocationListener* vectors = gum_make_call_listener(on_vector_enter, on_vector_leave, nullptr, nullptr);
    for (const auto& f : module_functions())  // `eh vector constructor iterator'(...) and `vector constructor iterator'(...)
      if (f.first.find("vector constructor iterator'(") != std::string::npos)
        gum_interceptor_attach(interceptor, f.second, vectors, nullptr);
#endif
  }
  gum_interceptor_end_transaction(interceptor);
  return failures;
}

/** Whether `t`, or what it jumps to, is one of the constructor's variants. */
bool reaches_ctor(gpointer t, void* const* ctors, std::size_t n) {
  for (int step = 0; step < 4 && t; ++step) {
    for (std::size_t v = 0; v < n; ++v)
      if (ctors[v] && t == ctors[v]) return true;
    t = through_stub(t);
  }
  return false;
}

int made_by_new(const void* self, void* const* ctors, std::size_t n) {
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return 0;
  guint64 sp = sp_of(ic->cpu_context);
  for (std::size_t k = 0; k < kAllocations && k < next_allocation; ++k) {
    Allocation& a = allocations[(next_allocation - 1 - k) % kAllocations];
    // Rule 1: what an operator new returned, nothing built in it yet; for a
    // `new[]`, an element: an address in what it returned.
    const auto* p = static_cast<const unsigned char*>(self);
    const auto* start = static_cast<const unsigned char*>(a.ptr);
    bool in = a.kind == kNewArray ? p >= start && p < start + a.size : a.ptr == self && !a.used;
    if (!in) continue;
    if (a.sp != sp) {
#if defined(_MSC_VER)
      // Rules 2 and 3 for an element MSVC's vector constructor iterator
      // constructs: the iterator was called from the frame that called the
      // operator new[], over these elements, with this constructor.
      if (a.kind == kNewArray)
        for (int d = vector_depth < 16 ? vector_depth : 16; d-- > 0;) {
          const VectorCtor& v = vector_ctors[d];
          if (v.sp == a.sp && p >= v.start && p < v.start + v.size && reaches_ctor(v.ctor, ctors, n)) return kNewArray;
        }
#endif
      return 0;  // rule 2: else it's a member or a base of what was allocated
    }
    // Rule 3: the caller calls the constructor itself, not a function that
    // reached it by a tail call.
    if (!reaches_ctor(call_target(gum_invocation_context_get_return_address(ic)), ctors, n)) return 0;
    if (a.kind == kNew) a.used = true;
    return a.kind;
  }
  return 0;
}

const void* return_slot(int where) {
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return nullptr;
  // The registers as the call arrived; which one holds the pointer is what
  // calibration measured for the result's key and size (result_where):
  // rdx with MSVC on x64 for a member function, after `this`, rcx for a free
  // one; rdi on x86-64 System V and rcx with MinGW, before `this`; x8 on
  // arm64, except with MSVC, x1 for a member function and x0 for a free one
  // returning a class that isn't a plain aggregate.
  return reinterpret_cast<const void*>(register_value(ic->cpu_context, where));
}

namespace {

SetjmpMark* fact_mark = nullptr;  // fact_registers' place to come back to
bool fact_seen = false;
guint64 fact_regs[abi::kRegisterCount];
guint64 fact_first = 0, fact_sp = 0;

void on_fact_enter(GumInvocationContext* ic, gpointer) {
  if (fact_seen) return;
  for (int k = 0; k < abi::kRegisterCount; ++k) fact_regs[k] = register_value(ic->cpu_context, k);
  fact_first = first_arg(ic->cpu_context);
  fact_sp = sp_of(ic->cpu_context);
  fact_seen = true;
}

}  // namespace

void fact_back() {
#if REPLAY_JUMP_RESTORE
  jump_restore(*fact_mark);
#else
  jump_longjmp(*fact_mark);
#endif
}

bool fact_registers(void* code, void (*call)(), unsigned long long* regs, unsigned long long* first,
                    unsigned long long* sp) {
  GumInterceptor* interceptor = gum_interceptor_obtain();
  // Attached for good: the probe isn't called again, and a listener that
  // never fires costs nothing.
  GumInvocationListener* listener = gum_make_call_listener(on_fact_enter, nullptr, nullptr, nullptr);
  if (gum_interceptor_attach(interceptor, code, listener, nullptr) != GUM_ATTACH_OK) return false;
  fact_seen = false;
  unsigned state = 0;
  gum_interceptor_save(&state);
  SetjmpMark mark;
  fact_mark = &mark;
  if (REPLAY_MARK_SETJMP(mark) == 0) {
    call();  // doesn't return: the probe jumps back once entered
  } else {
    gum_interceptor_restore(&state);  // the jump skipped the probe's leave bookkeeping
  }
  fact_mark = nullptr;
  for (int k = 0; k < abi::kRegisterCount; ++k) regs[k] = fact_regs[k];
  if (first) *first = fact_first;
  if (sp) *sp = fact_sp;
  return fact_seen;
}

Json caller_frames() {
  Json frames = Json::array();
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return frames;
  // A return address is the instruction after the call; one byte back lies
  // inside the call itself, in the calling function.
  auto ra = static_cast<guint8*>(gum_invocation_context_get_return_address(ic));
  frames.push(frame_at(ra - 1));
  return frames;
}

}  // namespace replay
