// Replay's C++ harness interface: what the generated header (replay_gen.py)
// and the fixed runner (runner.cpp) use.  Test-only; code under test never
// includes it.
//
// The generated header builds a SymbolMap: one Entry per function the
// recording names, made from a pointer to member (methods) or from the class
// and parameter types (constructors, which have no address), and one
// MemberEntry per dotted name.  In the implementation view
// (REPLAY_INTERCEPT), an Entry also carries a hook: a member function of a
// Hook class, whose `this` is really the hooked object, so it has the
// original's calling convention on every ABI.

#pragma once

#include <Replay.hpp>

#include <csetjmp>
#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "json.h"

#if defined(_MSC_VER)
#pragma warning(disable : 4611)  // setjmp with C++ objects: Replay's jumps skip no destructors
#endif

namespace replay {

// ---- values: JSON to and from C++ --------------------------------------------

template <class T>
struct Value;

template <>
struct Value<int> {
  static Json to(int v) { return Json(v); }
  static bool from(const Json& j, int& out) {
    if (j.kind != Json::Int) return false;
    out = static_cast<int>(j.i);
    return true;
  }
};

template <>
struct Value<long long> {
  static Json to(long long v) { return Json(v); }
  static bool from(const Json& j, long long& out) {
    if (j.kind != Json::Int) return false;
    out = j.i;
    return true;
  }
};

template <>
struct Value<bool> {
  static Json to(bool v) { return Json::boolean(v); }
  static bool from(const Json& j, bool& out) {
    if (j.kind != Json::Bool) return false;
    out = j.b;
    return true;
  }
};

template <>
struct Value<std::string> {
  static Json to(const std::string& v) { return Json(v); }
  static bool from(const Json& j, std::string& out) {
    if (j.kind != Json::String) return false;
    out = j.s;
    return true;
  }
};

template <class T>
using Plain = std::remove_cv_t<std::remove_reference_t<T>>;

template <class T>
Json to_json(const T& v) { return Value<Plain<T>>::to(v); }

template <class... A>
Json args_json(const A&... a) {
  Json j = Json::array();
  (j.push(to_json(a)), ...);
  return j;
}

// ---- choosing an overload by its parameter types --------------------------------

/** sig<int>::of(&Array::set) is the non-const set(int); csig for a const one. */
template <class... A>
struct sig {
  template <class C, class R>
  static constexpr auto of(R (C::*p)(A...)) { return p; }
};
template <class... A>
struct csig {
  template <class C, class R>
  static constexpr auto of(R (C::*p)(A...) const) { return p; }
};

template <class M>
struct Traits;
template <class C, class R, class... A>
struct Traits<R (C::*)(A...)> {
  using Class = C;
  using Ret = R;
  using Args = std::tuple<Plain<A>...>;
};
template <class C, class R, class... A>
struct Traits<R (C::*)(A...) const> {
  using Class = C;
  using Ret = R;
  using Args = std::tuple<Plain<A>...>;
};

// ---- code addresses of member functions -----------------------------------------

/** The code address in a pointer to a non-virtual member function (its first word). */
template <class M>
void* code_address(M m) {
  void* p;
  static_assert(sizeof(m) >= sizeof(p), "unexpected member pointer size");
  std::memcpy(&p, &m, sizeof p);
  return p;
}

// ---- the engine (engine.cpp) ----------------------------------------------------

/** A place the not-implemented signal can jump back to. */
struct Env {
  std::jmp_buf buf;
  unsigned gum_state = 0;
};
void push_env(Env* env);
void pop_env();
void save_gum(Env* env);     // frida-gum's invocation state; no-ops without interception
void restore_gum(Env* env);

/** How an intercepted call is handled. */
struct CallState {
  bool pass = true;  ///< not matched: an API's inside, init, or teardown
  int index = -1;    ///< its entry among the running record's calls
};
CallState begin_call(const char* id, const void* self, const Json& args, bool ctor);
void end_real(const CallState& call, const Json& result, const void* self);
const Json& end_played_back(const CallState& call);
[[noreturn]] void unexpected_exception(const CallState& call, const char* id, const std::string& what);
[[noreturn]] void fail_error(const std::string& reason, const std::string& message);

template <class R>
R answer(const Json& j, const char* id) {
  Plain<R> out{};
  if (!Value<Plain<R>>::from(j, out))
    fail_error("invalid_recording", std::string(id) + ": the recorded result " + j.dump() +
                                        " doesn't fit the function's return type");
  return out;
}

// ---- objects the harness constructs (REPLAY.md "Objects the harness constructs")

struct SlotBase {
  virtual ~SlotBase() = default;
};

template <class T>
class Slot : public SlotBase {
 public:
  template <class... Args>
  T& construct(Args&&... args) {  // the only way to construct T
    object_ = ::new (static_cast<void*>(storage_)) T(std::forward<Args>(args)...);
    return *object_;
  }
  ~Slot() override {
    if (object_) object_->~T();
  }

 private:
  alignas(T) unsigned char storage_[sizeof(T)];
  T* object_ = nullptr;  // set once the constructor has returned
};

/** Keep a top-level object until the end of the run. */
void keep(std::unique_ptr<SlotBase> slot);

// ---- the symbol map ---------------------------------------------------------------

using Args = std::vector<Json>;

struct Entry {
  std::string id;   ///< full function identifier, as in the recording
  std::string cls;  ///< the class it belongs to
  bool ctor = false;
  std::function<void*(const Args&, std::string&)> construct;     ///< top-level constructor
  std::function<Json(void*, const Args&, std::string&)> call;    ///< top-level method
  bool hooked = false;                                           ///< intercepted (implementation view)
  void* target = nullptr;                                        ///< hooked method's code
  void* replacement = nullptr;                                   ///< its hook
  void** original = nullptr;                                     ///< where frida-gum puts the trampoline
  std::vector<std::pair<void*, void**>> ctor_hooks;              ///< hooked constructor: hook per variant
};

struct MemberEntry {
  std::string cls;     ///< owning class
  std::string member;  ///< member name
  std::function<const void*(const void*)> address;  ///< member address from the owner's
};

struct SymbolMap {
  std::vector<Entry> entries;
  std::vector<MemberEntry> members;
};

template <auto P, std::size_t... I>
Json call_with(void* self, const Args& args, std::string& err, std::index_sequence<I...>) {
  using T = Traits<decltype(P)>;
  using C = typename T::Class;
  using R = typename T::Ret;
  typename T::Args values;
  if (args.size() != sizeof...(I)) {
    err = "expects " + std::to_string(sizeof...(I)) + " arguments, the recording gives " +
          std::to_string(args.size());
    return Json();
  }
  bool ok = (Value<std::tuple_element_t<I, typename T::Args>>::from(args[I], std::get<I>(values)) &&
             ... && true);
  if (!ok) {
    err = "an argument doesn't fit its parameter's type";
    return Json();
  }
  C* obj = static_cast<C*>(self);
  if constexpr (std::is_void_v<R>) {
    (obj->*P)(std::get<I>(values)...);
    return Json();
  } else {
    return to_json((obj->*P)(std::get<I>(values)...));
  }
}

/** A top-level method. */
template <auto P>
Entry method(const char* id, const char* cls) {
  Entry e;
  e.id = id;
  e.cls = cls;
  e.call = [](void* self, const Args& args, std::string& err) {
    return call_with<P>(self, args, err,
                        std::make_index_sequence<std::tuple_size_v<typename Traits<decltype(P)>::Args>>{});
  };
  return e;
}

template <class C, class... A, std::size_t... I>
void* construct_with(const Args& args, std::string& err, std::index_sequence<I...>) {
  std::tuple<A...> values;
  if (args.size() != sizeof...(A)) {
    err = "expects " + std::to_string(sizeof...(A)) + " arguments, the recording gives " +
          std::to_string(args.size());
    return nullptr;
  }
  bool ok = (Value<A>::from(args[I], std::get<I>(values)) && ... && true);
  if (!ok) {
    err = "an argument doesn't fit its parameter's type";
    return nullptr;
  }
  auto slot = std::make_unique<Slot<C>>();
  C& obj = slot->construct(std::get<I>(values)...);
  keep(std::move(slot));
  return &obj;
}

/** A top-level constructor. */
template <class C, class... A>
Entry constructor(const char* id, const char* cls) {
  Entry e;
  e.id = id;
  e.cls = cls;
  e.ctor = true;
  e.construct = [](const Args& args, std::string& err) {
    return construct_with<C, Plain<A>...>(args, err, std::index_sequence_for<A...>{});
  };
  return e;
}

// ---- dotted names: private members through explicit instantiation ----------------

template <class Tag>
struct Member {
  static typename Tag::type ptr;
};
template <class Tag>
typename Tag::type Member<Tag>::ptr;

template <class Tag, typename Tag::type P>
struct Steal {
  struct Init {
    Init() { Member<Tag>::ptr = P; }
  };
  static Init init;
};
template <class Tag, typename Tag::type P>
typename Steal<Tag, P>::Init Steal<Tag, P>::init;

template <class Tag, class Owner>
MemberEntry member(const char* cls, const char* name) {
  return {cls, name, [](const void* owner) -> const void* {
            return &(static_cast<const Owner*>(owner)->*Member<Tag>::ptr);
          }};
}

#ifdef REPLAY_INTERCEPT
// ---- hooks (implementation view) --------------------------------------------------

// A hook calls the original through frida-gum's trampoline. With MSVC that's a
// pointer to member, since a member function takes `this` before a hidden
// return pointer, unlike a free function. With the Itanium C++ ABI (GCC,
// Clang) it's a plain function pointer taking `this` first, which has the same
// calling convention there: a pointer to member can't hold every address,
// since on x86-64 its lowest bit marks a virtual function, and a trampoline
// can be at an odd address.
#if defined(_MSC_VER)
#define REPLAY_MEMBER_ORIGINAL 1
#endif

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...)> {
  static inline const char* id = nullptr;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline R (Hook::*original)(A...) = nullptr;
  R call_original(A... a) { return (this->*original)(a...); }
#else
  static inline R (*original)(Hook*, A...) = nullptr;
  R call_original(A... a) { return original(this, a...); }
#endif

  R replacement(A... a) {
    const void* self = this;
    CallState call = begin_call(id, self, args_json(a...), false);
    if (call.pass) return call_original(a...);
    Env env;
    save_gum(&env);
    push_env(&env);
    if (setjmp(env.buf) == 0) {
      try {
        if constexpr (std::is_void_v<R>) {
          call_original(a...);
          pop_env();
          end_real(call, Json(), self);
          return;
        } else {
          R r = call_original(a...);
          pop_env();
          end_real(call, to_json(r), self);
          return r;
        }
      } catch (const std::exception& e) {
        unexpected_exception(call, id, e.what());
      } catch (...) {
        unexpected_exception(call, id, "an exception that isn't a std::exception");
      }
    }
    pop_env();
    restore_gum(&env);
    const Json& played = end_played_back(call);
    if constexpr (!std::is_void_v<R>) return answer<R>(played, id);
  }
};

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline const char* id = nullptr;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline R (Hook::*original)(A...) const = nullptr;
  R call_original(A... a) const { return (this->*original)(a...); }
#else
  static inline R (*original)(const Hook*, A...) = nullptr;
  R call_original(A... a) const { return original(this, a...); }
#endif

  R replacement(A... a) const {
    const void* self = this;
    CallState call = begin_call(id, self, args_json(a...), false);
    if (call.pass) return call_original(a...);
    Env env;
    save_gum(&env);
    push_env(&env);
    if (setjmp(env.buf) == 0) {
      try {
        if constexpr (std::is_void_v<R>) {
          call_original(a...);
          pop_env();
          end_real(call, Json(), self);
          return;
        } else {
          R r = call_original(a...);
          pop_env();
          end_real(call, to_json(r), self);
          return r;
        }
      } catch (const std::exception& e) {
        unexpected_exception(call, id, e.what());
      } catch (...) {
        unexpected_exception(call, id, "an exception that isn't a std::exception");
      }
    }
    pop_env();
    restore_gum(&env);
    const Json& played = end_played_back(call);
    if constexpr (!std::is_void_v<R>) return answer<R>(played, id);
  }
};

/** A hooked method; it can be a top-level call too. */
template <auto P>
Entry hooked_method(const char* id, const char* cls) {
  using H = Hook<P>;
  H::id = id;
  Entry e = method<P>(id, cls);
  e.hooked = true;
  e.target = code_address(P);
  e.replacement = code_address(&H::replacement);
  e.original = reinterpret_cast<void**>(&H::original);
  return e;
}

/** One hook per constructor variant found (Itanium C1/C2 may both exist). */
template <class C, int K, class... A>
struct CtorHook {
  static inline const char* id = nullptr;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline void* (CtorHook::*original)(A...) = nullptr;
  void call_original(A... a) { (this->*original)(a...); }
#else
  static inline void (*original)(CtorHook*, A...) = nullptr;
  void call_original(A... a) { original(this, a...); }
#endif

  void* replacement(A... a) {
    void* self = this;
    CallState call = begin_call(id, self, args_json(a...), true);
    call_original(a...);  // constructors always run for real
    if (!call.pass) end_real(call, Json(), self);
    return self;  // some ABIs return `this` from a constructor
  }
};

template <class C, int K, class... A>
std::pair<void*, void**> ctor_hook(const char* id) {
  using H = CtorHook<C, K, A...>;
  H::id = id;
  return {code_address(&H::replacement), reinterpret_cast<void**>(&H::original)};
}

/** A hooked constructor; it can be a top-level call too. */
template <class C, class... A>
Entry hooked_constructor(const char* id, const char* cls) {
  Entry e = constructor<C, A...>(id, cls);
  e.hooked = true;
  e.ctor_hooks = {ctor_hook<C, 0, A...>(id), ctor_hook<C, 1, A...>(id), ctor_hook<C, 2, A...>(id),
                  ctor_hook<C, 3, A...>(id)};
  return e;
}
#endif

}  // namespace replay

/** Runs the whole test (REPLAY.md "Build and run protocol"); result() is the exit status. */
class Replay {
 public:
  Replay(std::function<void()> setup, std::function<void()> teardown, const replay::SymbolMap& map);
  int result() const { return status_; }

 private:
  int status_ = 2;
};
