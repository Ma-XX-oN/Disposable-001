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

#include <array>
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
template <class T, class Enable = void>
struct Value {
  static constexpr bool absent = true;
};

template <class T, class = void>
struct IsValue : std::true_type {};
template <class T>
struct IsValue<T, std::void_t<decltype(Value<T>::absent)>> : std::false_type {};

/** Whether T has a JSON form (a value), rather than being an object. */
template <class T>
constexpr bool is_value_v = IsValue<Plain<T>>::value;

template <>
struct Value<double> {
  static Json to(double v) { return Json::number(v); }
  static bool from(const Json& j, double& out) {
    if (!j.is_number()) return false;
    out = j.as_double();
    return true;
  }
};

/** A vector of values is a JSON array. */
template <class T>
struct Value<std::vector<T>, std::enable_if_t<IsValue<T>::value>> {
  static Json to(const std::vector<T>& v) {
    Json j = Json::array();
    for (const T& x : v) j.push(Value<T>::to(x));
    return j;
  }
  static bool from(const Json& j, std::vector<T>& out) {
    if (j.kind != Json::Array) return false;
    out.clear();
    for (const Json& e : j.a) {
      T x{};
      if (!Value<T>::from(e, x)) return false;
      out.push_back(x);
    }
    return true;
  }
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
  bool out_only = false;  ///< an out parameter with no `value`: it starts default-constructed
  bool move = false;      ///< a by-value object parameter moved, not copied, from `object`
};
using Args = std::vector<Arg>;

/** A raw or smart pointer: a set on its result names the object it points to. */
template <class T>
struct PointerLike : std::false_type {};
template <class T>
struct PointerLike<T*> : std::true_type {
  using Pointee = std::remove_const_t<T>;
  static const void* get(T* p) { return p; }
};
template <class T, class D>
struct PointerLike<std::unique_ptr<T, D>> : std::true_type {
  using Pointee = std::remove_const_t<T>;
  static const void* get(const std::unique_ptr<T, D>& p) { return p.get(); }
};
template <class T>
struct PointerLike<std::shared_ptr<T>> : std::true_type {
  using Pointee = std::remove_const_t<T>;
  static const void* get(const std::shared_ptr<T>& p) { return p.get(); }
};
template <class T>
constexpr bool is_pointer_like_v = PointerLike<Plain<T>>::value;

/** Whether a parameter of type P is an out or in/out value parameter: a non-const lvalue reference to a value. */
template <class P>
constexpr bool is_out_v = std::is_lvalue_reference_v<P> && !std::is_const_v<std::remove_reference_t<P>> &&
                          is_value_v<P>;

/** Whether a parameter of type P is an object passed by value, which an argument copies or moves into. */
template <class P>
constexpr bool by_value_object_v =
    !std::is_reference_v<P> && !is_value_v<P> && std::is_class_v<Plain<P>> && !is_pointer_like_v<P>;

/** A by-value object parameter, copied or moved from an object Replay holds: converts to the parameter. */
template <class P>
struct Source {
  Plain<P>* from = nullptr;
  bool move = false;
  operator Plain<P>() const { return move ? Plain<P>(std::move(*from)) : Plain<P>(*from); }
};

template <class P>
using HeldOf = std::conditional_t<
    is_value_v<P>, Plain<P>,
    std::conditional_t<std::is_pointer_v<Plain<P>>, Plain<P>,
                       std::conditional_t<by_value_object_v<P>, Source<P>, Plain<P>*>>>;

/**
 * A parameter of type P, filled from an Arg: a value is converted; a pointer
 * is the object's address (null for a null argument); a by-value object is
 * copied or moved into the parameter, which it initialises directly; an
 * object reference refers to the object.
 */
template <class P>
struct Param {
  using Held = HeldOf<P>;
  static bool get(const Arg& a, Held& out) {
    if constexpr (is_value_v<P>) {
      if (a.out_only) return true;
      return Value<Plain<P>>::from(a.value, out);
    } else if constexpr (std::is_pointer_v<Plain<P>>) {
      out = static_cast<Plain<P>>(a.object);
      return true;
    } else if constexpr (by_value_object_v<P>) {
      out.from = static_cast<Plain<P>*>(a.object);
      out.move = a.move;
      return out.from != nullptr;
    } else {
      out = static_cast<Plain<P>*>(a.object);
      return out != nullptr;
    }
  }
  static decltype(auto) pass(Held& h) {
    if constexpr (is_value_v<P> || by_value_object_v<P>)
      return (h);
    else if constexpr (std::is_pointer_v<Plain<P>>)
      return h;
    else
      return (*h);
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
  const void* slot = nullptr;          ///< by value through a hidden pointer: the caller's object
  std::vector<Json> outs;              ///< top-level call: each out parameter's value afterwards, else null
};

/**
 * Whether the ABI returns a T from a member function through a hidden pointer
 * to the caller's object, rather than in registers. MSVC: always, for a class.
 * Itanium (x86-64 System V and arm64): a type that isn't trivial for the
 * purposes of calls, or larger than 16 bytes. (An arm64 aggregate of up to
 * four floating-point members comes back in registers even when larger; this
 * proof doesn't use one.)
 */
template <class T>
constexpr bool returned_in_memory() {
#if defined(_MSC_VER)
  return true;
#else
  constexpr bool trivial_for_calls =
      std::is_trivially_destructible_v<T> &&
      (std::is_trivially_copy_constructible_v<T> || std::is_trivially_move_constructible_v<T>);
  return !trivial_for_calls || sizeof(T) > 16;
#endif
}

/** The type a member function returns, as a plain type: for a member declared by a result's `set`. */
template <auto P>
using RetOf = Plain<typename Traits<decltype(P)>::Ret>;

template <class R>
Ret ret_of(const Plain<R>& r) {
  Ret ret;
  if constexpr (is_value_v<R>) {
    ret.value = to_json(r);
  } else if constexpr (is_pointer_like_v<R>) {
    // The object pointed to, which stays put however the pointer is moved;
    // a null pointer is the value null.
    ret.object = PointerLike<Plain<R>>::get(r);
    ret.reference = true;
    ret.type = &typeid(typename PointerLike<Plain<R>>::Pointee);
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
/**
 * A hooked call, before it runs. `addrs` holds each argument's object, for
 * the recording's objects and copies and moves (null for a constructor): what
 * a reference or pointer refers to, or a by-value parameter itself.
 */
CallState begin_call(const char* id, const void* self, const Json& args, bool ctor, const void* const* addrs);
void end_real(const CallState& call, const Ret& result, const void* self);
/** A real call threw: returns if it's the exception the recording expects, else fails. */
void end_real_exception(const CallState& call, const char* id, const std::type_info& type, const char* what);
/** A played-back call: throws its recorded exception, or returns its result form (null if none). */
const Json& end_played_back(const CallState& call);
/** A played-back call's value. */
Json played_value(const CallState& call, const Json& form);
/**
 * A played-back call's object, built by `build`: binds it, or waits for its
 * copy or move. `slot` is the caller's object when it came by value through a
 * hidden pointer.
 */
void played_object(const CallState& call, const Json& form, const void* object, bool reference, bool trivial,
                   const void* slot);
/** The recorded form of a matched call's out or in/out parameter `index`, or nullptr if it isn't one. */
const Json* out_form(const CallState& call, std::size_t index);
/** After a real call: checks out parameter `index` against `expected`, and binds its name. */
void out_real(const CallState& call, std::size_t index, const Json& actual);
/** After a played-back call: the value to write into out parameter `index` (its `expected`); binds its name. */
Json out_played(const CallState& call, std::size_t index);
#ifdef REPLAY_INTERCEPT
/** intercept.cpp: the hidden pointer to the caller's object, as the running hooked call arrived with it. */
const void* return_slot();
/**
 * intercept.cpp: whether the running hooked constructor, of `self`, was
 * called by a `new` expression (REPLAY.md "Constructions in calls"): `self`
 * is a pointer an operator new returned that nothing has been constructed
 * into yet, both were entered with the same stack pointer, and the call
 * instruction before the constructor's return address calls one of its `n`
 * variants in `ctors`, directly or through an import stub.
 */
bool made_by_new(const void* self, void* const* ctors, std::size_t n);
/** Whether hooks pass calls straight through now: an API's inside, init, teardown or Replay's own call. */
bool passing();
#endif
/** A copy or move assignment of a type a recording copies or moves into a name. */
void assigned(bool move, const void* target, const void* source);
/** A copy or move construction of a type an argument copies or moves: the next matched call checks it. */
void constructed(bool move, const void* target, const void* source);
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
R played_back_object(const CallState& call, const Json& form, const char* id, const void* slot) {
  using T = Plain<R>;
  if constexpr (is_pointer_like_v<R>) {
    // REPLAY.md's ownership table: a raw pointer borrows an object Replay
    // owns; a smart pointer owns one Replay built for it. `null` is a null
    // pointer.
    using U = typename PointerLike<T>::Pointee;
    if (form.kind == Json::Null) return T();
    if constexpr (std::is_pointer_v<T>) {
      auto kept = std::make_unique<Slot<U>>();
      build(kept->storage(), typeid(U), form, id, &default_construct<U>);
      U& obj = kept->adopt();
      keep(std::move(kept));
      played_object(call, form, &obj, true, false, nullptr);
      return &obj;
    } else {
      void* storage = ::operator new(sizeof(U));  // as `new U`, so the smart pointer's delete matches
      build(storage, typeid(U), form, id, &default_construct<U>);
      U* obj = std::launder(static_cast<U*>(storage));
      played_object(call, form, obj, true, false, nullptr);
      return T(obj);
    }
  } else if constexpr (std::is_reference_v<R>) {
    auto kept = std::make_unique<Slot<T>>();  // Replay owns it; the code under test borrows it
    build(kept->storage(), typeid(T), form, id, &default_construct<T>);
    T& obj = kept->adopt();
    keep(std::move(kept));
    played_object(call, form, &obj, true, std::is_trivially_copyable_v<T>, nullptr);
    return obj;
  } else {
    Slot<T> made;  // moved into the caller's return value, then destroyed
    build(made.storage(), typeid(T), form, id, &default_construct<T>);
    T& obj = made.adopt();
    played_object(call, form, &obj, false, std::is_trivially_copyable_v<T>, slot);
    return std::move(obj);
  }
}

// ---- the symbol map ---------------------------------------------------------------

/** One hook for one variant of a constructor (Itanium's C1 and C2 may both exist). */
struct CtorVariant {
  void* replacement = nullptr;
  void** original = nullptr;  ///< where frida-gum puts the trampoline
  void** target = nullptr;    ///< where the variant's own code address goes, or null
};

struct Entry {
  std::string id;   ///< full function identifier, as in the recording
  std::string new_id;  ///< hooked constructor: its `new T::T(...)` identifier, when the recording names it
  std::string cls;  ///< the class it belongs to
  bool ctor = false;
  const std::type_info* params = nullptr;                        ///< constructor: typeid(void (*)(A...)), to find its symbol
  std::function<void*(const Args&, std::string&)> construct;     ///< top-level constructor
  std::function<Ret(void*, const Args&, std::string&)> call;     ///< top-level method, or a check
  bool hooked = false;                                           ///< intercepted (implementation view)
  bool optional = false;                                         ///< a hook that may find nothing to patch
  void* target = nullptr;                                        ///< method's code
  void* replacement = nullptr;                                   ///< its hook
  void** original = nullptr;                                     ///< where frida-gum puts the trampoline
  std::vector<CtorVariant> ctor_hooks;                           ///< hooked constructor: hook per variant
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

/** A top-level call's out parameter as JSON afterwards; null for any other parameter. */
template <class P, class H>
Json out_json(const H& held) {
  if constexpr (is_out_v<P>)
    return to_json(held);
  else
    return Json();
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
  Ret ret;
  if constexpr (std::is_void_v<R>) {
    invoke();
  } else if constexpr (is_value_v<R> || std::is_reference_v<R>) {
    R r = invoke();
    ret = ret_of<R>(r);
  } else {
    auto slot = std::make_unique<Slot<R>>();  // Replay owns it, built straight from the call
    R& made = slot->emplace(invoke);
    keep(std::move(slot));
    ret = ret_of<R>(made);
  }
  ret.outs = {out_json<std::tuple_element_t<I, Params>>(std::get<I>(held))...};
  return ret;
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

/** After a matched call, out parameter `index`: checked when the call was real, written when played back. */
template <class P, class V>
void after_param(const CallState& call, std::size_t index, bool real, V& v) {
  if constexpr (is_out_v<P>) {
    if (!out_form(call, index)) return;
    if (real) {
      out_real(call, index, to_json(v));
    } else if (!Value<Plain<P>>::from(out_played(call, index), v)) {
      fail_error("invalid_recording", "an out parameter's expected value doesn't fit its type");
    }
  }
}

template <class... P, class... V>
void after_params(const CallState& call, bool real, V&... v) {
  std::size_t index = 0;
  (after_param<P>(call, index++, real, v), ...);
  (void)index;
}

/**
 * One matched call: run it for real, or play it back when it raises the
 * signal. `after` handles its out parameters. A class returned by value
 * through a hidden pointer lands in the caller's object, which the hook's own
 * copy of the result isn't unless the compiler applied NRVO, so the pointer is
 * read as the call arrived (REPLAY.md "C++ objects and constructors").
 */
template <class R, class F, class G>
R run_hooked(const char* id, const void* self, const Json& args, const void* const* addrs, F&& original,
             G&& after) {
  const void* slot = nullptr;
  if constexpr (!std::is_void_v<R> && !std::is_reference_v<R> && !is_value_v<R> && !is_pointer_like_v<R>) {
    if constexpr (returned_in_memory<Plain<R>>()) slot = return_slot();
  }
  CallState call = begin_call(id, self, args, false, addrs);
  if (call.pass) return original();
  Env env;
  save_gum(&env);
  push_env(&env);
  if (setjmp(env.buf) == 0) {
    try {
      if constexpr (std::is_void_v<R>) {
        original();
        pop_env();
        after(call, true);
        end_real(call, Ret{}, self);
        return;
      } else {
        R r = original();
        pop_env();
        after(call, true);
        Ret ret = ret_of<R>(r);
        ret.slot = slot;
        end_real(call, ret, self);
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
  after(call, false);
  if constexpr (std::is_void_v<R>)
    return;
  else if constexpr (is_value_v<R>)
    return answer<R>(played_value(call, form), id);
  else
    return played_back_object<R>(call, form, id, slot);
}

/**
 * Whether a by-value parameter of type A comes in by address: an object that
 * isn't trivially copyable, in every ABI tested (on MSVC, unless its size is
 * 1, 2, 4 or 8 bytes). A hook then declares it as a reference, the same in
 * the ABI, and passes the caller's own copy on rather than making another
 * (REPLAY.md "C++ objects and constructors").
 */
template <class A>
constexpr bool indirect_v() {
  if constexpr (!by_value_object_v<A>) {
    return false;
  } else {
#if defined(_MSC_VER)
    constexpr std::size_t n = sizeof(Plain<A>);
    return !std::is_trivially_copyable_v<Plain<A>> && n != 1 && n != 2 && n != 4 && n != 8;
#else
    return !std::is_trivially_copyable_v<Plain<A>>;
#endif
  }
}

/**
 * A hook's parameter for a parameter of type A. A class template, not an
 * alias: MSVC 19.52 rejects an alias template expanded over a pack in Hook's
 * const specialization (error C3528), which 19.44 accepts.
 */
template <class A>
struct HookParamOf {
  using type = std::conditional_t<indirect_v<A>(), Plain<A>&, A>;
};

/** The object an argument refers to: a reference's or pointer's, or a by-value parameter itself. */
template <class A, class V>
const void* address_of(V& v) {
  if constexpr (std::is_pointer_v<Plain<A>>)
    return v;
  else
    return &v;
}

template <class A, class V>
void destroy_one(V& v) {
  if constexpr (indirect_v<A>())
    v.~V();
  else
    (void)v;
}

/** On MSVC the function called destroys its by-value arguments, so a played-back call's hook does. */
template <class... A, class... V>
void destroy_played_back(V&... v) {
#if defined(_MSC_VER)
  (destroy_one<A>(v), ...);
#else
  ((void)v, ...);
#endif
}

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...)> {
  static inline const char* id = nullptr;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline R (Hook::*original)(typename HookParamOf<A>::type...) = nullptr;
  R call_original(typename HookParamOf<A>::type... a) { return (this->*original)(static_cast<typename HookParamOf<A>::type&&>(a)...); }
#else
  static inline R (*original)(Hook*, typename HookParamOf<A>::type...) = nullptr;
  R call_original(typename HookParamOf<A>::type... a) { return original(this, static_cast<typename HookParamOf<A>::type&&>(a)...); }
#endif

  R replacement(typename HookParamOf<A>::type... a) {
    const std::array<const void*, sizeof...(A) + 1> addrs{address_of<A>(a)..., nullptr};
    return run_hooked<R>(
        id, this, args_json(a...), addrs.data(),
        [&]() -> R { return call_original(static_cast<typename HookParamOf<A>::type&&>(a)...); },
        [&](const CallState& call, bool real) {
          after_params<A...>(call, real, a...);
          if (!real) destroy_played_back<A...>(a...);
        });
  }
};

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline const char* id = nullptr;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline R (Hook::*original)(typename HookParamOf<A>::type...) const = nullptr;
  R call_original(typename HookParamOf<A>::type... a) const { return (this->*original)(static_cast<typename HookParamOf<A>::type&&>(a)...); }
#else
  static inline R (*original)(const Hook*, typename HookParamOf<A>::type...) = nullptr;
  R call_original(typename HookParamOf<A>::type... a) const { return original(this, static_cast<typename HookParamOf<A>::type&&>(a)...); }
#endif

  R replacement(typename HookParamOf<A>::type... a) const {
    const std::array<const void*, sizeof...(A) + 1> addrs{address_of<A>(a)..., nullptr};
    return run_hooked<R>(
        id, this, args_json(a...), addrs.data(),
        [&]() -> R { return call_original(static_cast<typename HookParamOf<A>::type&&>(a)...); },
        [&](const CallState& call, bool real) {
          after_params<A...>(call, real, a...);
          if (!real) destroy_played_back<A...>(a...);
        });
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

/**
 * One hook per constructor variant found (Itanium C1/C2 may both exist). A
 * `new T(...)` and a plain construction reach the same constructor; the hook
 * tells them apart, and a form the recording doesn't name runs unmatched.
 */
/** The code of each variant of a constructor, as hooked: a call to any of them is a call to it. */
template <class C, class... A>
struct CtorTargets {
  static inline void* addrs[4] = {};
};

template <class C, int K, class... A>
struct CtorHook {
  static inline const char* id = nullptr;      ///< the plain form's identifier, if the recording names it
  static inline const char* new_id = nullptr;  ///< the `new` form's, if the recording names it
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline void* (CtorHook::*original)(A...) = nullptr;
  void call_original(A... a) { (this->*original)(static_cast<A&&>(a)...); }
#else
  static inline void (*original)(CtorHook*, A...) = nullptr;
  void call_original(A... a) { original(this, static_cast<A&&>(a)...); }
#endif

  void* replacement(A... a) {
    void* self = this;
    const char* chosen = nullptr;
    if (!passing()) chosen = new_id && made_by_new(self, CtorTargets<C, A...>::addrs, 4) ? new_id : id;
    if (!chosen) {  // not matched: an API's inside, Replay's own, or a form the recording doesn't name
      call_original(static_cast<A&&>(a)...);
      return self;
    }
    CallState call = begin_call(chosen, self, args_json(a...), true, nullptr);
    call_original(static_cast<A&&>(a)...);  // constructors always run for real
    if (!call.pass) end_real(call, Ret{}, self);
    return self;  // some ABIs return `this` from a constructor
  }
};

/**
 * A copy (Move false) or move (Move true) constructor of T: confirms an
 * argument that a recording copies or moves into a by-value parameter.
 */
template <class T, bool Move, int K>
struct CopyCtorHook {
  using Source = std::conditional_t<Move, T&&, const T&>;
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline void* (CopyCtorHook::*original)(Source) = nullptr;
  void call_original(Source other) { (this->*original)(static_cast<Source>(other)); }
#else
  static inline void (*original)(CopyCtorHook*, Source) = nullptr;
  void call_original(Source other) { original(this, static_cast<Source>(other)); }
#endif

  void* replacement(Source other) {
    call_original(static_cast<Source>(other));
    constructed(Move, this, &other);
    return this;
  }
};

template <class T, bool Move>
Entry copy_ctor_entry(const char* cls) {
  using S = std::conditional_t<Move, T&&, const T&>;
  std::string name = cls;
  std::string last = name.substr(name.rfind(':') == std::string::npos ? 0 : name.rfind(':') + 1);
  Entry e;
  e.id = name + "::" + last + (Move ? "(" + name + "&&)" : "(const " + name + "&)");
  e.cls = cls;
  e.ctor = true;
  e.hooked = true;
  e.optional = true;  // a class with only a copy constructor has no move constructor to find
  e.params = &typeid(void (*)(S));
  e.ctor_hooks = {
      {code_address(&CopyCtorHook<T, Move, 0>::replacement),
       reinterpret_cast<void**>(&CopyCtorHook<T, Move, 0>::original), nullptr},
      {code_address(&CopyCtorHook<T, Move, 1>::replacement),
       reinterpret_cast<void**>(&CopyCtorHook<T, Move, 1>::original), nullptr},
      {code_address(&CopyCtorHook<T, Move, 2>::replacement),
       reinterpret_cast<void**>(&CopyCtorHook<T, Move, 2>::original), nullptr},
      {code_address(&CopyCtorHook<T, Move, 3>::replacement),
       reinterpret_cast<void**>(&CopyCtorHook<T, Move, 3>::original), nullptr}};
  return e;
}

/**
 * Hooks on T's copy and move constructors, for arguments the recording
 * copies or moves into a by-value parameter of type T. A trivially copyable
 * type is copied byte for byte, with no call to hook.
 */
template <class T>
std::vector<Entry> copy_constructors(const char* cls) {
  std::vector<Entry> out;
  if constexpr (!std::is_trivially_copyable_v<T>) {
    out.push_back(copy_ctor_entry<T, false>(cls));
    out.push_back(copy_ctor_entry<T, true>(cls));
  }
  return out;
}

template <class C, int K, class... A>
CtorVariant ctor_hook(const char* id, const char* new_id) {
  using H = CtorHook<C, K, A...>;
  H::id = id;
  H::new_id = new_id;
  return {code_address(&H::replacement), reinterpret_cast<void**>(&H::original), &CtorTargets<C, A...>::addrs[K]};
}

/**
 * A hooked constructor; it can be a top-level call too. `new_id` names its
 * `new T::T(...)` form, when the recording does; `plain` says whether the
 * recording names the plain form too.
 */
template <class C, class... A>
Entry hooked_constructor(const char* id, const char* cls, const char* new_id = "", bool plain = true) {
  Entry e = constructor<C, A...>(id, cls);
  e.hooked = true;
  e.new_id = new_id;
  const char* plain_id = plain ? id : nullptr;
  const char* new_form = *new_id ? new_id : nullptr;
  e.ctor_hooks = {ctor_hook<C, 0, A...>(plain_id, new_form), ctor_hook<C, 1, A...>(plain_id, new_form),
                  ctor_hook<C, 2, A...>(plain_id, new_form), ctor_hook<C, 3, A...>(plain_id, new_form)};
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
