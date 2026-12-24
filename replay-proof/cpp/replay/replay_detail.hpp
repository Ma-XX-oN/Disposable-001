// Replay's C++ harness interface: what the generated header (replay_gen.py)
// and the fixed runner (runner.cpp) use.  Test-only; code under test never
// includes it.
//
// The generated header builds a SymbolMap: one Entry per function the
// recording names, made from a pointer to member (methods) or from the class
// and parameter types (constructors, which have no address), and one
// MemberEntry per dotted name.  It also holds a Builder per constructor a
// played-back object is built with (`value`), and an ExceptionEntry per
// exception the recording names.  In the implementation view
// (REPLAY_INTERCEPT), an Entry also carries a hook: a member function of a
// Hook class, whose `this` is really the hooked object, so it has the
// original's calling convention on every ABI.  A type copied or moved into a
// name gets hooks on its copy and move assignment operators.

#pragma once

#include <Replay.hpp>

#include <csetjmp>
#include <cstddef>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include "json.h"

#if defined(_MSC_VER)
#pragma warning(disable : 4611)  // setjmp with C++ objects: Replay's jumps skip no destructors
#endif

namespace replay {

template <class T>
using Plain = std::remove_cv_t<std::remove_reference_t<T>>;

// ---- values: JSON to and from C++ --------------------------------------------

/** A type with no JSON form: an object, referred to by name. */
template <class T>
struct Value {
  static constexpr bool absent = true;
};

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

template <class T, class = void>
struct IsValue : std::true_type {};
template <class T>
struct IsValue<T, std::void_t<decltype(Value<T>::absent)>> : std::false_type {};

/** Whether T has a JSON form (a value), rather than being an object. */
template <class T>
constexpr bool is_value_v = IsValue<Plain<T>>::value;

template <class T>
Json to_json(const T& v) {
  if constexpr (is_value_v<T>)
    return Value<Plain<T>>::to(v);
  else
    return Json("<object>");  // objects are matched by name, not by value
}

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
  using Params = std::tuple<A...>;
};
template <class C, class R, class... A>
struct Traits<R (C::*)(A...) const> {
  using Class = C;
  using Ret = R;
  using Params = std::tuple<A...>;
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

// ---- arguments the harness passes ---------------------------------------------------

/** A recorded argument: a value, or an object bound to a name. */
struct Arg {
  Json value;
  void* object = nullptr;
};
using Args = std::vector<Arg>;

/** A parameter of type P, filled from an Arg: a value is converted, an object passed by reference. */
template <class P>
struct Param {
  using Held = std::conditional_t<is_value_v<P>, Plain<P>, Plain<P>*>;
  static bool get(const Arg& a, Held& out) {
    if constexpr (is_value_v<P>) {
      return Value<Plain<P>>::from(a.value, out);
    } else {
      out = static_cast<Plain<P>*>(a.object);
      return out != nullptr;
    }
  }
  static Plain<P>& pass(Held& h) {
    if constexpr (is_value_v<P>)
      return h;
    else
      return *h;
  }
};

template <class... P, std::size_t... I>
bool fill(std::tuple<typename Param<P>::Held...>& held, const Args& args, std::string& err,
          std::index_sequence<I...>) {
  if (args.size() != sizeof...(P)) {
    err = "expects " + std::to_string(sizeof...(P)) + " arguments, the recording gives " +
          std::to_string(args.size());
    return false;
  }
  if (!(Param<P>::get(args[I], std::get<I>(held)) && ... && true)) {
    err = "an argument doesn't fit its parameter's type";
    return false;
  }
  return true;
}

// ---- what a call returned ---------------------------------------------------------

/** What a call returned: a value, or an object (REPLAY.md "Returned objects"). */
struct Ret {
  Json value;                          ///< a value
  const void* object = nullptr;        ///< an object: where it is
  bool reference = false;              ///< returned by reference: `object` is the object referred to
  bool trivial = false;                ///< trivially copyable: copied or moved with no call to hook
  const std::type_info* type = nullptr;
};

template <class R>
Ret ret_of(const Plain<R>& r) {
  Ret ret;
  if constexpr (is_value_v<R>) {
    ret.value = to_json(r);
  } else {
    ret.object = &r;
    ret.reference = std::is_reference_v<R>;
    ret.trivial = std::is_trivially_copyable_v<Plain<R>>;
    ret.type = &typeid(Plain<R>);
  }
  return ret;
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

/** While one exists, Replay itself is calling the code: hooks pass calls straight through. */
class Internal {
 public:
  Internal();
  ~Internal();
  Internal(const Internal&) = delete;
  Internal& operator=(const Internal&) = delete;

 private:
  bool previous_;
};

/** How an intercepted call is handled. */
struct CallState {
  bool pass = true;  ///< not matched: an API's inside, init, teardown or Replay's own call
  int index = -1;    ///< its entry among the running record's calls
};
CallState begin_call(const char* id, const void* self, const Json& args, bool ctor);
void end_real(const CallState& call, const Ret& result, const void* self);
/** A real call threw: returns if it's the exception the recording expects, else fails. */
void end_real_exception(const CallState& call, const char* id, const std::type_info& type, const char* what);
/** A played-back call: throws its recorded exception, or returns its result form (null if none). */
const Json& end_played_back(const CallState& call);
/** A played-back call's value. */
Json played_value(const CallState& call, const Json& form);
/** A played-back call's object, built by `build`: binds it, or waits for its copy or move. */
void played_object(const CallState& call, const Json& form, const void* object, bool reference, bool trivial);
/** A copy or move assignment of a type a recording copies or moves into a name. */
void assigned(bool move, const void* target, const void* source);
/** Constructs a played-back object of `type` into `storage`, from the form's `value` or by `fallback`. */
void build(void* storage, const std::type_info& type, const Json& form, const char* id,
           void (*fallback)(void* storage, const char* id));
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
  /** Constructs T straight from what `f` returns, so it's never copied or moved. */
  template <class F>
  T& emplace(F&& f) {
    object_ = ::new (static_cast<void*>(storage_)) T(f());
    return *object_;
  }
  void* storage() { return storage_; }
  /** Takes the object something else constructed in storage(). */
  T& adopt() {
    object_ = std::launder(reinterpret_cast<T*>(storage_));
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

/** A played-back object without `value`: its default constructor, if it has one. */
template <class T>
void default_construct(void* storage, const char* id) {
  if constexpr (std::is_default_constructible_v<T>)
    ::new (storage) T();
  else
    fail_error("invalid_recording", std::string(id) + ": a played-back " + typeid(T).name() +
                                        " needs a \"value\", since it has no default constructor");
}

/** The object a played-back call returns (REPLAY.md "Returned objects"). */
template <class R>
R played_back_object(const CallState& call, const Json& form, const char* id) {
  using T = Plain<R>;
  if constexpr (std::is_reference_v<R>) {
    auto slot = std::make_unique<Slot<T>>();  // Replay owns it; the code under test borrows it
    build(slot->storage(), typeid(T), form, id, &default_construct<T>);
    T& obj = slot->adopt();
    keep(std::move(slot));
    played_object(call, form, &obj, true, std::is_trivially_copyable_v<T>);
    return obj;
  } else {
    Slot<T> made;  // moved into the caller's return value, then destroyed
    build(made.storage(), typeid(T), form, id, &default_construct<T>);
    T& obj = made.adopt();
    played_object(call, form, &obj, false, std::is_trivially_copyable_v<T>);
    return std::move(obj);
  }
}

// ---- the symbol map ---------------------------------------------------------------

struct Entry {
  std::string id;   ///< full function identifier, as in the recording
  std::string cls;  ///< the class it belongs to
  bool ctor = false;
  const std::type_info* params = nullptr;                        ///< constructor: typeid(void (*)(A...)), to find its symbol
  std::function<void*(const Args&, std::string&)> construct;     ///< top-level constructor
  std::function<Ret(void*, const Args&, std::string&)> call;     ///< top-level method, or a check
  bool hooked = false;                                           ///< intercepted (implementation view)
  void* target = nullptr;                                        ///< method's code
  void* replacement = nullptr;                                   ///< its hook
  void** original = nullptr;                                     ///< where frida-gum puts the trampoline
  std::vector<std::pair<void*, void**>> ctor_hooks;              ///< hooked constructor: hook per variant
};

struct MemberEntry {
  std::string cls;     ///< owning class
  std::string member;  ///< member name
  std::function<const void*(const void*)> address;  ///< member address from the owner's
};

/** A constructor a played-back object is built with (`value`). */
struct Builder {
  std::string id;
  const std::type_info* type = nullptr;
  std::function<bool(void* storage, const Args&, std::string& err)> build;
};

/** An exception the recording names, by its type or by a constructor call. */
struct ExceptionEntry {
  std::string name;  ///< the type's name, or the constructor's identifier
  const std::type_info* type = nullptr;
  std::function<void(const Args&, std::string& err)> raise;  ///< throws one; sets err if it can't
};

struct SymbolMap {
  std::vector<Entry> entries;
  std::vector<MemberEntry> members;
  std::vector<Builder> builders;
  std::vector<ExceptionEntry> exceptions;
};

/** The map, with each type's assignment hooks spliced into its entries. */
inline SymbolMap make_map(std::vector<Entry> entries, std::vector<MemberEntry> members,
                          std::vector<Builder> builders, std::vector<ExceptionEntry> exceptions,
                          std::initializer_list<std::vector<Entry>> assignments = {}) {
  for (const auto& group : assignments) entries.insert(entries.end(), group.begin(), group.end());
  return {std::move(entries), std::move(members), std::move(builders), std::move(exceptions)};
}

template <auto P, std::size_t... I>
Ret call_with(void* self, const Args& args, std::string& err, std::index_sequence<I...> seq) {
  using T = Traits<decltype(P)>;
  using C = typename T::Class;
  using R = typename T::Ret;
  using Params = typename T::Params;
  std::tuple<typename Param<std::tuple_element_t<I, Params>>::Held...> held;
  if (!fill<std::tuple_element_t<I, Params>...>(held, args, err, seq)) return Ret{};
  C* obj = static_cast<C*>(self);
  auto invoke = [&]() -> R {
    return (obj->*P)(Param<std::tuple_element_t<I, Params>>::pass(std::get<I>(held))...);
  };
  if constexpr (std::is_void_v<R>) {
    invoke();
    return Ret{};
  } else if constexpr (is_value_v<R> || std::is_reference_v<R>) {
    R r = invoke();
    return ret_of<R>(r);
  } else {
    auto slot = std::make_unique<Slot<R>>();  // Replay owns it, built straight from the call
    R& made = slot->emplace(invoke);
    keep(std::move(slot));
    return ret_of<R>(made);
  }
}

/** A top-level method, or a function a check calls. */
template <auto P>
Entry method(const char* id, const char* cls) {
  Entry e;
  e.id = id;
  e.cls = cls;
  e.target = code_address(P);
  e.call = [](void* self, const Args& args, std::string& err) {
    return call_with<P>(self, args, err,
                        std::make_index_sequence<std::tuple_size_v<typename Traits<decltype(P)>::Params>>{});
  };
  return e;
}

template <class C, class... A, std::size_t... I>
void* construct_with(const Args& args, std::string& err, std::index_sequence<I...> seq) {
  std::tuple<typename Param<A>::Held...> held;
  if (!fill<A...>(held, args, err, seq)) return nullptr;
  auto slot = std::make_unique<Slot<C>>();
  C& obj = slot->construct(Param<A>::pass(std::get<I>(held))...);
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
  e.params = &typeid(void (*)(A...));
  e.construct = [](const Args& args, std::string& err) {
    return construct_with<C, A...>(args, err, std::index_sequence_for<A...>{});
  };
  return e;
}

template <class C, class... A, std::size_t... I>
bool build_with(void* storage, const Args& args, std::string& err, std::index_sequence<I...> seq) {
  std::tuple<typename Param<A>::Held...> held;
  if (!fill<A...>(held, args, err, seq)) return false;
  ::new (storage) C(Param<A>::pass(std::get<I>(held))...);
  return true;
}

/** A constructor named in a result's `value`. */
template <class C, class... A>
Builder builder(const char* id) {
  return {id, &typeid(C), [](void* storage, const Args& args, std::string& err) {
            return build_with<C, A...>(storage, args, err, std::index_sequence_for<A...>{});
          }};
}

/** An exception named by its type; played back with its default constructor. */
template <class C>
ExceptionEntry exception_type(const char* name) {
  return {name, &typeid(C), [](const Args&, std::string& err) {
            if constexpr (std::is_default_constructible_v<C>)
              throw C();
            else
              err = "has no default constructor, so a played-back one is written as a constructor call";
          }};
}

template <class C, class... A, std::size_t... I>
void throw_with(const Args& args, std::string& err, std::index_sequence<I...> seq) {
  std::tuple<typename Param<A>::Held...> held;
  if (!fill<A...>(held, args, err, seq)) return;
  throw C(Param<A>::pass(std::get<I>(held))...);
}

/** An exception named by a constructor call; played back with that constructor. */
template <class C, class... A>
ExceptionEntry exception_ctor(const char* id) {
  return {id, &typeid(C), [](const Args& args, std::string& err) {
            throw_with<C, A...>(args, err, std::index_sequence_for<A...>{});
          }};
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

/** One matched call: run it for real, or play it back when it raises the signal. */
template <class R, class F>
R run_hooked(const char* id, const void* self, const Json& args, F&& original) {
  CallState call = begin_call(id, self, args, false);
  if (call.pass) return original();
  Env env;
  save_gum(&env);
  push_env(&env);
  if (setjmp(env.buf) == 0) {
    try {
      if constexpr (std::is_void_v<R>) {
        original();
        pop_env();
        end_real(call, Ret{}, self);
        return;
      } else {
        R r = original();
        pop_env();
        end_real(call, ret_of<R>(r), self);
        return r;
      }
    } catch (const std::exception& e) {
      pop_env();
      restore_gum(&env);  // the exception skipped the leave bookkeeping of any hooks it passed
      end_real_exception(call, id, typeid(e), e.what());
      throw;  // the exception the recording expects: on to the code under test
    } catch (...) {
      pop_env();
      restore_gum(&env);
      unexpected_exception(call, id, "an exception that isn't a std::exception");
    }
  }
  pop_env();
  restore_gum(&env);
  const Json& form = end_played_back(call);
  if constexpr (std::is_void_v<R>)
    return;
  else if constexpr (is_value_v<R>)
    return answer<R>(played_value(call, form), id);
  else
    return played_back_object<R>(call, form, id);
}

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
    return run_hooked<R>(id, this, args_json(a...), [&]() -> R { return call_original(a...); });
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
    return run_hooked<R>(id, this, args_json(a...), [&]() -> R { return call_original(a...); });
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
    if (!call.pass) end_real(call, Ret{}, self);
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

/** A copy (Move false) or move (Move true) assignment operator of T: confirms a `copy` or `move`. */
template <class T, bool Move>
struct AssignHook {
  using Source = std::conditional_t<Move, T&&, const T&>;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline T& (AssignHook::*original)(Source) = nullptr;
  T& call_original(Source other) { return (this->*original)(static_cast<Source>(other)); }
#else
  static inline T& (*original)(AssignHook*, Source) = nullptr;
  T& call_original(Source other) { return original(this, static_cast<Source>(other)); }
#endif

  T& replacement(Source other) {
    T& result = call_original(static_cast<Source>(other));
    assigned(Move, this, &other);  // after the assignment, so that checks see the result
    return result;
  }
};

template <class T, class S, class = void>
struct HasAssign : std::false_type {};
template <class T, class S>
struct HasAssign<T, S, std::void_t<decltype(static_cast<T& (T::*)(S)>(&T::operator=))>> : std::true_type {};

template <class T, bool Move>
Entry assign_entry() {
  using H = AssignHook<T, Move>;
  using S = typename H::Source;
  Entry e;
  e.id = std::string(typeid(T).name()) + (Move ? " move assignment" : " copy assignment");
  e.hooked = true;
  e.target = code_address(static_cast<T& (T::*)(S)>(&T::operator=));
  e.replacement = code_address(&H::replacement);
  e.original = reinterpret_cast<void**>(&H::original);
  return e;
}

/**
 * Hooks on the copy and move assignment operators of the type P returns, so
 * that Replay sees a `copy` or `move` happen. A trivially copyable type has
 * none to hook: it's copied byte for byte.
 */
template <auto P>
std::vector<Entry> assignments() {
  using T = Plain<typename Traits<decltype(P)>::Ret>;
  std::vector<Entry> out;
  if constexpr (!std::is_trivially_copyable_v<T>) {
    if constexpr (HasAssign<T, const T&>::value) out.push_back(assign_entry<T, false>());
    if constexpr (HasAssign<T, T&&>::value) out.push_back(assign_entry<T, true>());
  }
  return out;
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
