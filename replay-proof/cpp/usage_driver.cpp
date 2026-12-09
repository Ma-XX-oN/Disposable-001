// Usage side: runs the real Stack against the recorded FixedArray.
//
// Neither Stack nor FixedArray contains Replay code.  This driver replaces
// FixedArray's constructor, set() and get() with frida-gum trampolines, so the
// unchanged Stack calls reach Replay.  The usage build turns inlining off so
// that header-defined functions keep one shared, hookable copy.

#include <cstdio>
#include <cstring>
#include <exception>
#include <set>
#include <string>
#include <vector>

#include "frida-gum.h"
#include "replay_engine.h"
#include "stack.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

replay::Engine* engine = nullptr;

using CtorFn = FixedArray* (*)(FixedArray*, int);
using SetFn = void (*)(FixedArray*, int, int);
using GetFn = int (*)(const FixedArray*, int);

const int kMaxCtors = 4;
CtorFn orig_ctor[kMaxCtors] = {};
SetFn orig_set = nullptr;
GetFn orig_get = nullptr;

/** One frame of the caller's stack, from frida-gum's debug-symbol lookup. */
Json frame_at(gpointer address) {
  Json f = Json::object();
  GumDebugSymbolDetails d;
  if (gum_symbol_details_from_address(address, &d)) {
    f.set("file", std::string(d.file_name))
        .set("line", static_cast<long long>(d.line_number))
        .set("column", static_cast<long long>(d.column))
        .set("function", std::string(d.symbol_name));
  } else {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%p", address);
    f.set("address", std::string(buf));
  }
  return f;
}

/** Frames starting at the hooked function's caller. */
Json caller_frames() {
  Json frames = Json::array();
  GumInvocationContext* ic = gum_interceptor_get_current_invocation();
  if (!ic) return frames;
  // A return address is the instruction after the call; one byte back lies
  // inside the call itself, which maps to the calling line.
  auto ra = static_cast<guint8*>(gum_invocation_context_get_return_address(ic));
  frames.push(frame_at(ra - 1));
  return frames;
}

template <int K>
FixedArray* hook_ctor(FixedArray* self, int n) {
  if (engine->depth > 0) return orig_ctor[K](self, n);
  Json args = Json::array();
  args.push(n);
  auto plan = engine->begin("FixedArray", "__init__", self, args);
  if (plan.claimed) {
    ++engine->depth;
    orig_ctor[K](self, n);
    --engine->depth;
  }
  engine->bind(self);
  engine->advance(plan.claimed);
  return self;
}

void hook_set(FixedArray* self, int i, int v) {
  if (engine->depth > 0) { orig_set(self, i, v); return; }
  Json args = Json::array();
  args.push(i).push(v);
  auto plan = engine->begin("FixedArray", "set", self, args);
  if (plan.claimed) {
    ++engine->depth;
    orig_set(self, i, v);
    --engine->depth;
    engine->check_result(Json());
  }
  engine->advance(plan.claimed);
}

int hook_get(const FixedArray* self, int i) {
  if (engine->depth > 0) return orig_get(self, i);
  Json args = Json::array();
  args.push(i);
  auto plan = engine->begin("FixedArray", "get", self, args);
  int r;
  if (plan.claimed) {
    ++engine->depth;
    r = orig_get(self, i);
    --engine->depth;
    engine->check_result(Json(r));
  } else {
    r = static_cast<int>((*plan.expected)["result"].i);
  }
  engine->advance(plan.claimed);
  return r;
}

/** Address of a non-virtual member function (first word of the pointer). */
template <typename M>
gpointer member_address(M m) {
  gpointer p;
  static_assert(sizeof(m) >= sizeof(p), "unexpected member pointer size");
  std::memcpy(&p, &m, sizeof p);
  return p;
}

/** Constructor addresses found by debug-symbol name; constructors have no taking-the-address syntax. */
std::vector<gpointer> find_constructors(std::string& names) {
  std::set<gpointer> found;
  const char* patterns[] = {"FixedArray::FixedArray", "*FixedArray::FixedArray*",
                            "*FixedArrayC1E*", "*FixedArrayC2E*"};
  for (const char* pattern : patterns) {
    GArray* hits = gum_find_functions_matching(pattern);
    for (guint k = 0; k < hits->len; ++k) {
      gpointer address = g_array_index(hits, gpointer, k);
      if (found.insert(address).second) {
        gchar* name = gum_symbol_name_from_address(address);
        names += std::string(names.empty() ? "" : ", ") + (name ? name : "?");
        g_free(name);
      }
    }
    g_array_free(hits, TRUE);
  }
  if (found.empty()) {
    // Debug-symbol lookup can be unavailable (on macOS it goes through Apple's
    // CoreSymbolication); the module's own symbol table always has the
    // constructors under their mangled names (C1 = complete, C2 = base).
    struct Seen { std::set<gpointer>* found; std::string* names; };
    Seen seen{&found, &names};
    gum_module_enumerate_symbols(
        gum_process_get_main_module(),
        [](const GumSymbolDetails* d, gpointer data) -> gboolean {
          auto* s = static_cast<Seen*>(data);
          std::string name = d->name ? d->name : "";
          if (name.find("FixedArrayC1E") != std::string::npos ||
              name.find("FixedArrayC2E") != std::string::npos) {
            if (s->found->insert(GSIZE_TO_POINTER(d->address)).second)
              *s->names += std::string(s->names->empty() ? "" : ", ") + name + " (symbol table)";
          }
          return TRUE;
        },
        &seen);
  }
  return std::vector<gpointer>(found.begin(), found.end());
}

/** The consumer code under test; Replay checks its FixedArray calls. */
void scenario() {
  Stack s(10);
  s.push(3);
  s.push(5);
  s.peek();
  s.pop();
  s.pop();
}

int error(const std::string& reason, const std::string& message) {
  Json r = Json::object();
  r.set("status", "ERROR").set("reason", reason).set("message", message);
  replay::Engine::write_result(r);
  return 2;
}

const char* replace_text(GumReplaceReturn r) {
  switch (r) {
    case GUM_REPLACE_OK: return "ok";
    case GUM_REPLACE_WRONG_SIGNATURE: return "wrong signature";
    case GUM_REPLACE_ALREADY_REPLACED: return "already replaced";
    case GUM_REPLACE_POLICY_VIOLATION: return "policy violation (the OS refused to patch code)";
    case GUM_REPLACE_WRONG_TYPE: return "wrong type";
    default: return "unknown";
  }
}

}  // namespace

int main() {
  try {
    replay::Engine eng;
    engine = &eng;
    eng.frames = caller_frames;

#ifdef _WIN32
    // frida-gum loads dbghelp.dll from its own module's folder unless one is
    // already loaded, and never falls back to the system's copy.
    LoadLibraryW(L"dbghelp.dll");
#endif
    gum_init_embedded();
    GumInterceptor* interceptor = gum_interceptor_obtain();
    std::string ctor_names;
    std::vector<gpointer> ctors = find_constructors(ctor_names);
    if (ctors.empty() || ctors.size() > kMaxCtors) {
      std::string seen;
      for (const char* pattern : {"*FixedArray*", "*!*FixedArray*", "usage!*FixedArray*"}) {
        GArray* hits = gum_find_functions_matching(pattern);
        seen += std::string(" [") + pattern + "]";
        for (guint k = 0; k < hits->len; ++k) {
          gchar* name = gum_symbol_name_from_address(g_array_index(hits, gpointer, k));
          seen += std::string(" ") + (name ? name : "?");
          g_free(name);
        }
        g_array_free(hits, TRUE);
      }
      GumDebugSymbolDetails d;
      gboolean have = gum_symbol_details_from_address(member_address(&FixedArray::set), &d);
      seen += std::string("; FixedArray::set address resolves to: ") +
              (have ? std::string(d.symbol_name) + " in " + d.file_name + ":" + std::to_string(d.line_number)
                    : std::string("nothing"));
      return error("hook_install_failed",
                   "found " + std::to_string(ctors.size()) + " FixedArray constructors: " + ctor_names +
                       "; functions matching:" + seen);
    }
    std::fprintf(stderr, "constructors: %s\n", ctor_names.c_str());

    using HookCtor = FixedArray* (*)(FixedArray*, int);
    HookCtor ctor_hooks[kMaxCtors] = {hook_ctor<0>, hook_ctor<1>, hook_ctor<2>, hook_ctor<3>};
    struct Target { const char* name; gpointer address; gpointer hook; gpointer* original; };
    std::vector<Target> targets;
    for (size_t k = 0; k < ctors.size(); ++k)
      targets.push_back({"FixedArray::FixedArray", ctors[k], reinterpret_cast<gpointer>(ctor_hooks[k]),
                         reinterpret_cast<gpointer*>(&orig_ctor[k])});
    targets.push_back({"FixedArray::set", member_address(&FixedArray::set),
                       reinterpret_cast<gpointer>(hook_set), reinterpret_cast<gpointer*>(&orig_set)});
    targets.push_back({"FixedArray::get", member_address(&FixedArray::get),
                       reinterpret_cast<gpointer>(hook_get), reinterpret_cast<gpointer*>(&orig_get)});

    gum_interceptor_begin_transaction(interceptor);
    std::string failures;
    for (const auto& t : targets) {
      GumReplaceReturn r = gum_interceptor_replace(interceptor, t.address, t.hook, t.original, nullptr);
      // One Itanium constructor variant can be a bare branch to the other;
      // frida-gum follows it to the variant already hooked.
      bool alias = r == GUM_REPLACE_ALREADY_REPLACED && t.hook != reinterpret_cast<gpointer>(hook_set) &&
                   t.hook != reinterpret_cast<gpointer>(hook_get);
      if (alias) std::fprintf(stderr, "%s at %p resolves to an already hooked constructor\n", t.name, t.address);
      else if (r != GUM_REPLACE_OK) failures += std::string(t.name) + ": " + replace_text(r) + "; ";
    }
    gum_interceptor_end_transaction(interceptor);
    if (!failures.empty()) return error("hook_install_failed", failures);

    scenario();
    Json result = eng.finish();
    replay::Engine::write_result(result);
    return result["status"].s == "PASS" ? 0 : 1;
  } catch (const std::exception& e) {
    return error("harness_error", e.what());
  }
}
