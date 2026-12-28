// The implementation view's interception (REPLAY.md "Playback"): frida-gum
// trampolines on every function the generated map marks as hooked.  Methods
// are found by the code address in their pointer to member; constructors,
// which have no address, by their identifier among the executable's symbols.

#include <cstring>
#include <string>
#include <vector>

#include "frida-gum.h"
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
        if (d->name && identifier_of(d->name) == *s->id) {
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

// ---- `new T(...)` or a plain construction? (REPLAY.md "Constructions in calls") ----
// Every operator new is attached to; each allocation's pointer and the stack
// pointer it was entered with are kept, in a ring that the listener fills
// without allocating, since its own allocations would reach it again.

guint64 sp_of(const GumCpuContext* c) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return c->sp;
#else
  return c->rsp;
#endif
}

struct Allocation {
  const void* ptr;
  guint64 sp;
  bool used;  // something was constructed into it
};
constexpr std::size_t kAllocations = 256;
Allocation allocations[kAllocations];
std::size_t next_allocation = 0;
guint64 entered_sp[64];
int new_depth = 0;

void on_new_enter(GumInvocationContext* ic, gpointer) {
  if (new_depth < 64) entered_sp[new_depth] = sp_of(ic->cpu_context);
  ++new_depth;
}

void on_new_leave(GumInvocationContext* ic, gpointer) {
  if (new_depth == 0) return;
  --new_depth;
  if (new_depth >= 64) return;
  allocations[next_allocation % kAllocations] = {gum_invocation_context_get_return_value(ic), entered_sp[new_depth],
                                                 false};
  ++next_allocation;
}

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

/** Every `operator new(std::size_t)` in the process: the executable's own (MSVC's static runtime) or the C++ runtime's. */
std::vector<void*> operator_news() {
  std::vector<void*> found;
#ifdef _WIN32
  for (const auto& f : module_functions()) {
    bool seen = false;
    for (void* a : found) seen = seen || a == f.second;
    if (f.first == "operator new(unsigned __int64)" && !seen) found.push_back(f.second);
  }
#else
  struct Search {
    std::vector<void*>* found;
  } search{&found};
  gum_process_enumerate_modules(
      [](GumModule* m, gpointer data) -> gboolean {
        gum_module_enumerate_exports(
            m,
            [](const GumExportDetails* d, gpointer data) -> gboolean {
              std::string n = d->name ? d->name : "";
              std::size_t i = n.find_first_not_of('_');  // Mach-O names have an extra underscore
              if (i != std::string::npos && i > 0 && n.compare(i, std::string::npos, "Znwm") == 0) {
                auto* s = static_cast<Search*>(data);
                void* a = GSIZE_TO_POINTER(d->address);
                bool seen = false;
                for (void* f : *s->found) seen = seen || f == a;
                if (!seen) s->found->push_back(a);
              }
              return TRUE;
            },
            data);
        return TRUE;
      },
      &search);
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
      bool seen = false;
      for (void* t : done) seen = seen || t == e.target;
      if (seen) continue;
      done.push_back(e.target);
      GumReplaceReturn r = gum_interceptor_replace(interceptor, e.target, e.replacement, e.original, nullptr);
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
    if (!e.new_id.empty()) wants_new = true;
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
    std::vector<void*> news = operator_news();
    if (news.empty()) failures += "no operator new found to tell a new expression by; ";
    GumInvocationListener* listener = gum_make_call_listener(on_new_enter, on_new_leave, nullptr, nullptr);
    for (void* fn : news) gum_interceptor_attach(interceptor, fn, listener, nullptr);
  }
  gum_interceptor_end_transaction(interceptor);
  return failures;
}

bool made_by_new(const void* self, void* const* ctors, std::size_t n) {
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return false;
  guint64 sp = sp_of(ic->cpu_context);
  for (std::size_t k = 0; k < kAllocations && k < next_allocation; ++k) {
    Allocation& a = allocations[(next_allocation - 1 - k) % kAllocations];
    if (a.ptr != self || a.used) continue;  // rule 1: what an operator new returned, nothing built in it yet
    if (a.sp != sp) return false;           // rule 2: else it's a member or a base of what was allocated
    // Rule 3: the caller calls the constructor itself, not a function that
    // reached it by a tail call.
    gpointer t = call_target(gum_invocation_context_get_return_address(ic));
    for (int step = 0; step < 4 && t; ++step) {
      for (std::size_t v = 0; v < n; ++v)
        if (ctors[v] && t == ctors[v]) {
          a.used = true;
          return true;
        }
      t = through_stub(t);
    }
    return false;
  }
  return false;
}

const void* return_slot(bool member) {
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return nullptr;
  const GumCpuContext* cpu = ic->cpu_context;  // the registers as the call arrived
#if defined(__x86_64__) || defined(_M_X64)
#ifdef _WIN32
  // A member function: `this` in rcx, the pointer second; a free function: the pointer first.
  return reinterpret_cast<const void*>(member ? cpu->rdx : cpu->rcx);
#else
  (void)member;
  return reinterpret_cast<const void*>(cpu->rdi);  // System V: the pointer comes first, before `this`
#endif
#elif defined(__aarch64__)
  (void)member;
  return reinterpret_cast<const void*>(cpu->x[8]);  // AAPCS64: the indirect result register
#else
  (void)member;
  return nullptr;  // untested ABI (Windows on arm64 passes it elsewhere for a member function): bound at first use
#endif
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
