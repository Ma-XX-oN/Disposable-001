// The implementation view's interception (REPLAY.md "Playback"): frida-gum
// trampolines on every function the generated map marks as hooked.  Methods
// are found by the code address in their pointer to member; constructors,
// which have no address, by their identifier among the executable's symbols.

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
    if (variants.empty() || variants.size() > e.ctor_hooks.size()) {
      failures += e.id + ": found " + std::to_string(variants.size()) + " constructor symbols named " + symbol + "; ";
      continue;
    }
    for (size_t k = 0; k < variants.size(); ++k) {
      name_function(variants[k], e.id);
      GumReplaceReturn r = gum_interceptor_replace(interceptor, variants[k], e.ctor_hooks[k].first,
                                                   e.ctor_hooks[k].second, nullptr);
      // One Itanium variant can be a bare branch to the other; frida-gum
      // follows it to the variant already hooked.
      if (r != GUM_REPLACE_OK && r != GUM_REPLACE_ALREADY_REPLACED) failures += e.id + ": " + replace_text(r) + "; ";
    }
  }
  gum_interceptor_end_transaction(interceptor);
  return failures;
}

const void* return_slot() {
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return nullptr;
  const GumCpuContext* cpu = ic->cpu_context;  // the registers as the call arrived
#if defined(__x86_64__) || defined(_M_X64)
#ifdef _WIN32
  return reinterpret_cast<const void*>(cpu->rdx);  // a member function: `this` in rcx, the pointer second
#else
  return reinterpret_cast<const void*>(cpu->rdi);  // System V: the pointer comes first, before `this`
#endif
#elif defined(__aarch64__)
  return reinterpret_cast<const void*>(cpu->x[8]);  // AAPCS64: the indirect result register
#else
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
