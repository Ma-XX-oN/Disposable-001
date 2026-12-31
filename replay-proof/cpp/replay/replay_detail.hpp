// Replay's C++ harness interface: what the generated header (replay_gen.py)
// and the fixed runner (runner.cpp) use.  Test-only; code under test never
// includes it.
//
// The generated header builds a SymbolMap: one Entry per function the
// recording names, made from a pointer to member (methods) or from the class
// and parameter types (constructors, which have no address), and one
// MemberEntry per dotted name.  Every value the recording writes has a
// ValueEntry, keyed by where it is in the recording, holding the code that
// makes it as the program would (a function returning the value, compiled
// from the JSON as a C++ literal, a braced list or a construction) and, where
// it's checked, the code that compares it with operator== (REPLAY.md "C++
// objects and constructors", Values).  Every exception the recording names
// has an ExceptionEntry, with generated code to throw it and to catch that
// type.  In the implementation view (REPLAY_INTERCEPT), an Entry also carries
// a hook: a member function of a Hook class, whose `this` is really the
// hooked object, so it has the original's calling convention on every ABI.  A
// type copied or moved into a name gets hooks on its copy and move assignment
// operators.

#pragma once

#include <Replay.hpp>

#include <array>
#include <cmath>
#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "json.h"
#include "replay_abi.hpp"
#include "replay_jump.hpp"

// The facts calibration measured for this view's toolchain (calibrate.py,
// REPLAY.md "C++ objects and constructors", Calibration).
#ifdef REPLAY_CALIBRATION
#include REPLAY_CALIBRATION
#else
#error "a view is compiled with the header its calibration wrote, which REPLAY_CALIBRATION names"
#endif

namespace replay {

template <class T>
using Plain = std::remove_cv_t<std::remove_reference_t<T>>;

/** A type's name as the source writes it (engine.cpp). */
std::string type_name(const std::type_info& type);
[[noreturn]] void fail_error(const std::string& reason, const std::string& message);

/** Notes that call `index` (1-based) of a `compare` list failed, for the report; returns false (engine.cpp). */
bool compare_failed(int index);

/**
 * engine.cpp: where the object or value bound to `name` is, for a name
 * inside a value the generated code makes; ERROR if it isn't bound, or is a
 * value of a type other than `type`.
 */
const void* bound_address(const char* name, const std::type_info& type);

/**
 * A name inside a value, such as the {"get": "x"} in [{"get": "x"}, 3]: a
 * copy of what it's bound to, made when the value is, at run time, as the
 * program copies a named object into a braced list (REPLAY.md "Values").
 */
template <class T>
std::remove_cv_t<std::remove_reference_t<T>> bound(const char* name) {
  using U = std::remove_cv_t<std::remove_reference_t<T>>;
  return *static_cast<const U*>(bound_address(name, typeid(U)));
}

/** A name inside a construction's arguments, whose parameter types the generated code doesn't know. */
struct BoundAny {
  const char* name;
  template <class U>
  operator U() const {
    return bound<U>(name);
  }
};
inline BoundAny bound_any(const char* name) { return {name}; }

/**
 * A character type: char, wchar_t, char8_t, char16_t or char32_t. A recording
 * writes a character with its type, {"type": "char", "value": "a"}, and a
 * bare string or number where one goes is an ERROR (REPLAY.md "C++ objects
 * and constructors", Values). signed char and unsigned char are integers.
 */
template <class T>
struct IsChar : std::false_type {};
template <> struct IsChar<char> : std::true_type {};
template <> struct IsChar<wchar_t> : std::true_type {};
#if defined(__cpp_char8_t)
template <> struct IsChar<char8_t> : std::true_type {};
#endif
template <> struct IsChar<char16_t> : std::true_type {};
template <> struct IsChar<char32_t> : std::true_type {};
template <class T>
constexpr bool is_char_v = IsChar<std::remove_cv_t<T>>::value;

/** ERROR: a bare string or number, as `written`, where a character of `type` goes (engine.cpp). */
[[noreturn]] void bare_character(const std::string& written, const std::type_info& type);

/**
 * A number with a fraction, written both as a double and as a long double
 * literal: the one a program would write where a T goes, so a long double
 * keeps the digits a double can't hold.
 */
template <class T>
constexpr auto real(double d, long double ld) {
  if constexpr (std::is_same_v<std::remove_cv_t<std::remove_reference_t<T>>, long double>) {
    (void)d;
    return ld;
  } else {
    (void)ld;
    return d;
  }
}

/**
 * A bare JSON number at a position of type T: the literal's own value, which
 * converts as the literal would in the program. It stays a constant
 * expression, so a braced list checks narrowing as the program's would, and
 * an integer 0 stays a null pointer where only a null pointer converts.
 * Where a character goes, an ERROR, since a character is written with its
 * type.
 */
template <class T, class V>
constexpr auto number(V n) {
  using P = Plain<T>;
  if constexpr (is_char_v<P>) {
    bare_character(std::to_string(n), typeid(P));
    return P{};
  } else if constexpr (std::is_integral_v<V> && !std::is_convertible_v<V, P> &&
                       std::is_convertible_v<std::nullptr_t, P>) {
    if (n != 0) fail_error("invalid_recording", std::to_string(n) + " where a " + type_name(typeid(P)) + " goes");
    return P(nullptr);
  } else {
    return n;
  }
}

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

// ---- values written in a recording: literals the generated code uses ------------

/**
 * The code point of a one-character UTF-8 string, which must be no more than
 * `max`; ERROR for anything else, naming `type` (engine.cpp).
 */
char32_t one_character(const char* s, std::size_t n, char32_t max, const std::type_info& type);

/**
 * A bare JSON string at a position of type T: the string literal itself,
 * which then converts as it would in the program. Where a character goes, an
 * ERROR, since a character is written with its type.
 */
template <class T, std::size_t N>
decltype(auto) text(const char (&s)[N]) {
  using P = Plain<T>;
  if constexpr (is_char_v<P>) {
    bare_character("\"" + std::string(s, N - 1) + "\"", typeid(P));
    return P{};
  } else {
    return (s);
  }
}

/**
 * The string in a value written with its type, {"type": "T", "value": "..."}:
 * where T is a character type, the one character it holds, which must fit in
 * T, and in a char or char8_t, which hold UTF-8 code units, be ASCII;
 * otherwise the string literal itself, as in T{"..."}.
 */
template <class T, std::size_t N>
decltype(auto) typed_text(const char (&s)[N]) {
  using P = Plain<T>;
  if constexpr (is_char_v<P>) {
    constexpr bool unit = std::is_same_v<P, char>
#if defined(__cpp_char8_t)
                          || std::is_same_v<P, char8_t>
#endif
        ;
    constexpr char32_t max = unit ? 0x7F : static_cast<char32_t>(std::numeric_limits<P>::max());
    return static_cast<P>(one_character(s, N - 1, max, typeid(P)));
  } else {
    return (s);
  }
}

/** The element type of a container, for the elements of a braced list; void for anything else. */
template <class T, class = void>
struct ElemOf {
  using type = void;
};
template <class T>
struct ElemOf<T, std::void_t<typename T::value_type>> {
  using type = typename T::value_type;
};
template <class T>
using Elem = typename ElemOf<Plain<T>>::type;

/**
 * Equality as the code would test it, with operator==: a `const char*` is a
 * pointer like any other, and a recording that means its characters says so
 * with `compare`. NaN equals NaN, for a NaN the recording writes.
 */
template <class T>
bool equals(const T& a, const T& b) {
  if constexpr (std::is_floating_point_v<T>)
    return a == b || (std::isnan(a) && std::isnan(b));
  else
    return a == b;
}

/** A floating-point value within `epsilon` of `expected` (REPLAY.md "Values"). */
template <class T>
bool within(const T& a, long double expected, long double epsilon) {
  return std::fabs(static_cast<long double>(a) - expected) <= epsilon;
}

// ---- writing values as JSON, for failure reports ----------------------------------

template <class T, class = void>
struct Writer {
  static constexpr bool known = false;
};
template <class T>
constexpr bool writable_v = Writer<Plain<T>>::known;

template <class T>
Json write_json(const T& v);

/**
 * A character as a recording writes it, {"type": "char", "value": "a"}: the
 * character itself when its code is a Unicode character no more than `max`,
 * otherwise the code (engine.cpp).
 */
Json character_json(long long code, long long max, const std::type_info& type);

template <class T>
struct Writer<T, std::enable_if_t<std::is_arithmetic_v<T>>> {
  static constexpr bool known = true;
  static Json write(T v) {
    if constexpr (std::is_same_v<T, bool>) {
      return Json::boolean(v);
    } else if constexpr (is_char_v<T>) {
      constexpr bool unit = std::is_same_v<T, char>
#if defined(__cpp_char8_t)
                            || std::is_same_v<T, char8_t>
#endif
          ;
      return character_json(static_cast<long long>(v), unit ? 0x7F : 0x10FFFF, typeid(T));
    } else if constexpr (std::is_integral_v<T>) {
      if constexpr (std::is_unsigned_v<T> && sizeof(T) >= sizeof(long long)) {
        if (v > static_cast<T>(std::numeric_limits<long long>::max())) return Json::number(static_cast<double>(v));
      }
      return Json(static_cast<long long>(v));
    } else {
      return Json::number(static_cast<double>(v));
    }
  }
};
template <>
struct Writer<std::string> {
  static constexpr bool known = true;
  static Json write(const std::string& v) { return Json(v); }
};
template <>
struct Writer<std::string_view> {
  static constexpr bool known = true;
  static Json write(std::string_view v) { return Json(std::string(v)); }
};
// No Writer for const char*: it may not point to a NUL-terminated string, so
// Replay doesn't read through it; a report gives its type.
template <class T>
struct Writer<std::optional<T>, std::enable_if_t<writable_v<T>>> {
  static constexpr bool known = true;
  static Json write(const std::optional<T>& v) { return v ? write_json(*v) : Json(); }
};
template <class A, class B>
struct Writer<std::pair<A, B>, std::enable_if_t<writable_v<A> && writable_v<B>>> {
  static constexpr bool known = true;
  static Json write(const std::pair<A, B>& v) { return Json::array().push(write_json(v.first)).push(write_json(v.second)); }
};
template <class... A>
struct Writer<std::tuple<A...>, std::enable_if_t<(writable_v<A> && ...)>> {
  static constexpr bool known = true;
  static Json write(const std::tuple<A...>& v) {
    Json j = Json::array();
    std::apply([&](const A&... a) { (j.push(write_json(a)), ...); }, v);
    return j;
  }
};
template <class C>
Json write_sequence(const C& c) {
  Json j = Json::array();
  for (const auto& e : c) j.push(write_json(e));
  return j;
}
template <class T, class A>
struct Writer<std::vector<T, A>, std::enable_if_t<writable_v<T>>> {
  static constexpr bool known = true;
  static Json write(const std::vector<T, A>& v) { return write_sequence(v); }
};
template <class T, std::size_t N>
struct Writer<std::array<T, N>, std::enable_if_t<writable_v<T>>> {
  static constexpr bool known = true;
  static Json write(const std::array<T, N>& v) { return write_sequence(v); }
};
template <class T, class C, class A>
struct Writer<std::set<T, C, A>, std::enable_if_t<writable_v<T>>> {
  static constexpr bool known = true;
  static Json write(const std::set<T, C, A>& v) { return write_sequence(v); }
};
template <class T, class H, class E, class A>
struct Writer<std::unordered_set<T, H, E, A>, std::enable_if_t<writable_v<T>>> {
  static constexpr bool known = true;
  static Json write(const std::unordered_set<T, H, E, A>& v) { return write_sequence(v); }
};
/** A map: an object when its keys are strings, otherwise key-value pairs. */
template <class M>
Json write_map(const M& m) {
  using K = typename M::key_type;
  if constexpr (std::is_same_v<K, std::string> || std::is_same_v<K, std::string_view>) {
    Json j = Json::object();
    for (const auto& kv : m) j.set(std::string(kv.first), write_json(kv.second));
    return j;
  } else {
    Json j = Json::array();
    for (const auto& kv : m) j.push(Json::array().push(write_json(kv.first)).push(write_json(kv.second)));
    return j;
  }
}
template <class K, class V, class C, class A>
struct Writer<std::map<K, V, C, A>, std::enable_if_t<writable_v<K> && writable_v<V>>> {
  static constexpr bool known = true;
  static Json write(const std::map<K, V, C, A>& v) { return write_map(v); }
};
template <class K, class V, class H, class E, class A>
struct Writer<std::unordered_map<K, V, H, E, A>, std::enable_if_t<writable_v<K> && writable_v<V>>> {
  static constexpr bool known = true;
  static Json write(const std::unordered_map<K, V, H, E, A>& v) { return write_map(v); }
};

/** A value as JSON for a failure report: its JSON form, or {"type": its type's name}. */
template <class T>
Json write_json(const T& v) {
  if constexpr (writable_v<T>) {
    return Writer<Plain<T>>::write(v);
  } else {
    (void)v;
    return Json::object().set("type", type_name(typeid(Plain<T>)));
  }
}

template <class... A>
Json args_json(const A&... a) {
  Json j = Json::array();
  (j.push(write_json(a)), ...);
  return j;
}

// ---- values bound to names (`set`, then `get`) ---------------------------------------

template <class T, class = void>
struct HasEqual : std::false_type {};
template <class T>
struct HasEqual<T, std::void_t<decltype(std::declval<const T&>() == std::declval<const T&>())>> : std::true_type {};

/**
 * Whether Replay can safely keep a copy of a T bound to a name: a value it
 * can write as JSON, whose elements are values too, a trivially copyable
 * class, an enum, or a raw pointer, kept and compared by its address.  (A
 * container of non-copyable elements claims to be copyable, so the type
 * traits alone can't say.)
 */
template <class T>
constexpr bool keepable_v = writable_v<T> || std::is_enum_v<T> || std::is_pointer_v<T> ||
                            (std::is_class_v<T> && std::is_trivially_copyable_v<T>);

/** A value bound to a name: a copy of it, its equality, and its JSON for reports. */
struct TypedValue {
  const std::type_info* type = nullptr;
  std::shared_ptr<void> data;  ///< a copy, or null when Replay can't keep one
  bool (*equal)(const void*, const void*) = nullptr;
  Json json;
};
using Copier = std::shared_ptr<const TypedValue> (*)(const void*);

template <class T>
std::shared_ptr<const TypedValue> typed_copy(const void* p) {
  auto tv = std::make_shared<TypedValue>();
  const T& v = *static_cast<const T*>(p);
  tv->type = &typeid(T);
  tv->json = write_json(v);
  if constexpr (keepable_v<T>) {
    Internal internal;  // Replay's own copy: hooks pass it through
    tv->data = std::shared_ptr<void>(new T(v), [](void* q) { delete static_cast<T*>(q); });
    if constexpr (HasEqual<T>::value) {
      tv->equal = [](const void* a, const void* b) {
        return equals<T>(*static_cast<const T*>(a), *static_cast<const T*>(b));
      };
    }
  }
  return tv;
}

/**
 * The value a name bound by a `set` with an exact `expected` stands for: the
 * recorded value, made as the recording writes it, straight into Replay's own
 * storage. It equals the value returned, so nothing of the run's is copied,
 * whatever its type (REPLAY.md "Names").
 */
template <class T>
std::shared_ptr<const TypedValue> typed_made(T (*make)()) {
  auto tv = std::make_shared<TypedValue>();
  tv->type = &typeid(T);
  {
    Internal internal;  // Replay's own construction: a hooked constructor passes it through
    tv->data = std::shared_ptr<void>(new T(make()), [](void* q) { delete static_cast<T*>(q); });
  }
  tv->json = write_json(*static_cast<const T*>(tv->data.get()));
  if constexpr (HasEqual<T>::value) {
    tv->equal = [](const void* a, const void* b) {
      return equals<T>(*static_cast<const T*>(a), *static_cast<const T*>(b));
    };
  }
  return tv;
}
using Recorded = std::shared_ptr<const TypedValue> (*)();

// ---- the values and exceptions the recording writes: generated code -----------------

using AnyFn = void (*)();

/**
 * One value the recording writes, at `path`: made by `make`, checked by
 * `equal`, and, for a value with a `compare`, `self` checks that the value
 * passes its own compare (each null when unused).
 */
struct SlotBase;

struct ValueEntry {
  std::string path;
  const std::type_info* type = nullptr;  ///< Plain<T>
  AnyFn make = nullptr;                  ///< Plain<T> (*)()
  bool (*equal)(const void* actual) = nullptr;
  bool (*self)() = nullptr;
  /**
   * A played-back object (".val"): builds it, of the class `type` names,
   * which may be a subclass of the one returned, and gives its address as
   * the returned class, in storage Replay keeps (`kept`) or, when `kept` is
   * null, with `new`, for a smart pointer to own.
   */
  void* (*make_object)(const ValueEntry& e, std::unique_ptr<SlotBase>* kept) = nullptr;
  /** A played-back `std::unique_ptr` with a custom deleter: `make` calls the function its `from` names. */
  bool from = false;
  /** For a `set` with an exact `expected`: the recorded value its name stands for (typed_made). */
  Recorded recorded = nullptr;
};

template <class T>
ValueEntry value(const char* path, Plain<T> (*make)(), bool (*equal)(const void*), bool (*self)() = nullptr,
                 Recorded recorded = nullptr) {
  ValueEntry e{path, &typeid(Plain<T>), reinterpret_cast<AnyFn>(make), equal, self};
  e.recorded = recorded;
  return e;
}

/** Makes a value from its entry, which must hold one of exactly that type. */
template <class T>
Plain<T> make_value(const ValueEntry& e) {
  if (!e.make || *e.type != typeid(Plain<T>))
    fail_error("invalid_recording", e.path + ": there's no " + type_name(typeid(Plain<T>)) + " to make here");
  Internal internal;  // Replay's own construction: a hooked constructor passes it through
  return reinterpret_cast<Plain<T> (*)()>(e.make)();
}

template <class E, class = void>
struct HasWhat : std::false_type {};
template <class E>
struct HasWhat<E, std::void_t<decltype(std::declval<const E&>().what())>> : std::true_type {};

template <class E>
std::string what_of(const E& e) {
  if constexpr (HasWhat<E>::value)
    return e.what();
  else
    return (void)e, std::string();
}

/** An exception the recording names, at `path`: thrown by `raise`, recognised by `match`. */
struct ExceptionEntry {
  std::string path;
  std::string name;  ///< the type as the recording writes it
  const std::type_info* type = nullptr;
  void (*raise)() = nullptr;  ///< null where it's never played back
  /** 1: that type exactly; 2: a subclass of it; 0: anything else. Sets *what from what(), if it has one. */
  int (*match)(std::exception_ptr, std::string* what) = nullptr;
};

template <class E>
int match_exception(std::exception_ptr p, std::string* what) {
  try {
    std::rethrow_exception(p);
  } catch (const E& e) {
    if (what) *what = what_of(e);
    return typeid(e) == typeid(E) ? 1 : 2;
  } catch (...) {
    return 0;
  }
}

template <class E>
ExceptionEntry exception(const char* path, const char* name, void (*raise)()) {
  return {path, name, &typeid(E), raise, &match_exception<E>};
}

// ---- choosing an overload by its parameter types --------------------------------

/**
 * sig<int>::of(&Array::set) is the non-const set(int); csig for a const one.
 * sig also takes a free function or a static member, such as
 * sig<int, int>::of(&less).
 */
template <class... A>
struct sig {
  template <class C, class R>
  static constexpr auto of(R (C::*p)(A...)) { return p; }
  template <class R>
  static constexpr auto of(R (*p)(A...)) { return p; }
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
/** A free function or a static member: no class, no receiver. */
template <class R, class... A>
struct Traits<R (*)(A...)> {
  using Class = void;
  using Ret = R;
  using Params = std::tuple<A...>;
};

/** void (*)(A...) for a tuple of parameter types: its typeid spells them as the compiler does. */
template <class Tuple>
struct FnPtrOf;
template <class... A>
struct FnPtrOf<std::tuple<A...>> {
  using type = void (*)(A...);
};

/** Whether a pointer to member function is to a const-qualified one. */
template <class M>
struct IsConstMember : std::false_type {};
template <class C, class R, class... A>
struct IsConstMember<R (C::*)(A...) const> : std::true_type {};

/** Parameter I's type and the return type of the member function P: a value's type, in generated code. */
template <auto P, std::size_t I>
using ArgT = std::tuple_element_t<I, typename Traits<decltype(P)>::Params>;
template <auto P>
using RetT = typename Traits<decltype(P)>::Ret;

// ---- code addresses of member functions -----------------------------------------

/** The code address in a pointer to a non-virtual member function (its first word). */
template <class M>
void* code_address(M m) {
  void* p;
  static_assert(sizeof(m) >= sizeof(p), "unexpected member pointer size");
  std::memcpy(&p, &m, sizeof p);
  return p;
}

// ---- objects, pointers and arguments --------------------------------------------------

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

/** The type of the object a function returns: what a pointer points to, or the plain type. */
template <class R, class = void>
struct ObjectOf {
  using type = Plain<R>;
};
template <class R>
struct ObjectOf<R, std::enable_if_t<is_pointer_like_v<R> && !writable_v<R>>> {
  using type = typename PointerLike<Plain<R>>::Pointee;
};
template <class R>
using ObjectT = typename ObjectOf<R>::type;

/** The object an argument refers to: a reference's or pointer's, or a by-value parameter itself. */
template <class A, class V>
const void* address_of(V& v) {
  if constexpr (std::is_pointer_v<Plain<A>> && std::is_function_v<std::remove_pointer_t<Plain<A>>>)
    return reinterpret_cast<const void*>(v);  // a function pointer: no implicit conversion to void*
  else if constexpr (std::is_pointer_v<Plain<A>>)
    return v;
  else
    return &v;
}

/** What a call sees of one argument: the object it is, and the value, for comparisons. */
struct View {
  const void* identity = nullptr;  ///< an object: what a reference or pointer refers to, or the parameter
  const void* addr = nullptr;      ///< the value itself
  const std::type_info* type = nullptr;
  Copier copy = nullptr;
  bool refers = false;             ///< identity is what a reference or pointer refers to, not a by-value copy
};

template <class A, class V>
View view_of(V& v) {
  return {address_of<A>(v), &v, &typeid(Plain<A>), &typed_copy<Plain<A>>,
          std::is_reference_v<A> || std::is_pointer_v<Plain<A>>};
}

/** A recorded argument Replay passes: a value it makes, a bound value or object, or a copy or move. */
struct Arg {
  const ValueEntry* value = nullptr;        ///< a value the recording writes
  std::shared_ptr<const TypedValue> typed;  ///< a value bound to a name
  void* object = nullptr;                   ///< an object bound to a name (for a pointer, what it points to)
  bool out_only = false;                    ///< an out parameter with no value: it starts default-constructed
  bool source = false;                      ///< a by-value object copied or moved from `object`
  bool move = false;
};
using Args = std::vector<Arg>;

/**
 * A parameter of type P, filled from an Arg: a value is made in place, as
 * the program would make it; an object is referred to; a by-value object is
 * copied or moved from the one Replay holds, straight into the parameter.
 */
template <class P>
struct Held {
  using T = Plain<P>;
  alignas(T) unsigned char storage[sizeof(T)];
  T* made = nullptr;
  void* object = nullptr;
  bool source = false;
  bool move = false;

  Held() = default;
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;
  ~Held() {
    if (made) made->~T();
  }

  bool fill(const Arg& a, std::string& err) {
    if (a.value || a.typed || a.out_only) {
      if constexpr (std::is_abstract_v<T>) {
        err = "a value of an abstract type can't be made";
        return false;
      } else if (a.value) {
        made = ::new (static_cast<void*>(storage)) T(make_value<T>(*a.value));
      } else if (a.typed) {
        if (*a.typed->type != typeid(T) || !a.typed->data) {
          err = "the value bound to the name isn't a " + type_name(typeid(T));
          return false;
        }
        if constexpr (std::is_lvalue_reference_v<P> && std::is_const_v<std::remove_reference_t<P>>) {
          object = a.typed->data.get();  // a const reference to the value the name stands for: nothing copied
        } else if constexpr (keepable_v<T>) {
          Internal internal;
          made = ::new (static_cast<void*>(storage)) T(*static_cast<const T*>(a.typed->data.get()));
        } else {
          err = "a value of type " + type_name(typeid(T)) + " can't be passed by name";
          return false;
        }
      } else {
        if constexpr (std::is_default_constructible_v<T>) {
          made = ::new (static_cast<void*>(storage)) T();
        } else {
          err = "an out parameter of type " + type_name(typeid(T)) + " needs a value to start from";
          return false;
        }
      }
      return true;
    }
    object = a.object;
    source = a.source;
    move = a.move;
    if (!object && !std::is_pointer_v<T>) {
      err = "an argument of type " + type_name(typeid(T)) + " needs a value or a bound object";
      return false;
    }
    return true;
  }

  P pass() {
    if constexpr (std::is_lvalue_reference_v<P>) {
      if (made) return *made;
      return *static_cast<T*>(object);
    } else if constexpr (std::is_rvalue_reference_v<P>) {
      if (made) return std::move(*made);
      return std::move(*static_cast<T*>(object));
    } else if constexpr (std::is_pointer_v<T>) {
      if (made) return *made;
      if constexpr (std::is_function_v<std::remove_pointer_t<T>>)
        return reinterpret_cast<T>(object);  // a function pointer: static_cast can't take one from void*
      else
        return static_cast<T>(object);
    } else {
      if (made) return std::move(*made);
      T& from = *static_cast<T*>(object);
      if constexpr (std::is_copy_constructible_v<T>) {
        if (source && move) return T(std::move(from));
        return T(from);
      } else {
        return T(std::move(from));
      }
    }
  }
};

// ---- what a call returned ---------------------------------------------------------

/** What a call returned: a value, or an object (REPLAY.md "Returned objects"). */
struct Ret {
  Json value;                          ///< its JSON, for reports; null for an object
  const void* addr = nullptr;          ///< the value itself, for comparisons
  const std::type_info* vtype = nullptr;
  Copier copy = nullptr;
  const void* object = nullptr;        ///< an object: where it is
  bool reference = false;              ///< returned by reference: `object` is the object referred to
  bool trivial = false;                ///< trivially copyable: copied or moved with no call to hook
  const std::type_info* type = nullptr;
  const void* slot = nullptr;          ///< by value through a hidden pointer: the caller's object
  std::vector<View> outs;              ///< top-level call: each out parameter afterwards (empty View for others)
};

/** The type a member function returns, as a plain type: for a member declared by a result's `set`. */
template <auto P>
using RetOf = Plain<typename Traits<decltype(P)>::Ret>;

/** A value Replay can write as JSON is a value; any other class, or a pointer, is an object. */
template <class R>
Ret ret_of(const Plain<R>& r) {
  Ret ret;
  ret.addr = &r;
  ret.vtype = &typeid(Plain<R>);
  ret.copy = &typed_copy<Plain<R>>;
  if constexpr (writable_v<R>) {
    ret.value = write_json(r);
  } else if constexpr (is_pointer_like_v<R>) {
    // The object pointed to, which stays put however the pointer is moved;
    // a null pointer is the value null. A report names the pointer's own type.
    ret.object = PointerLike<Plain<R>>::get(r);
    ret.reference = true;
    ret.type = &typeid(Plain<R>);
  } else if constexpr (std::is_class_v<Plain<R>>) {
    ret.object = &r;
    ret.reference = std::is_reference_v<R>;
    ret.trivial = std::is_trivially_copyable_v<Plain<R>>;
    ret.type = &typeid(Plain<R>);
  } else {
    ret.value = write_json(r);
  }
  return ret;
}

/** A top-level call's out parameter afterwards: a View of its value, or an empty View. */
template <class P>
View out_view(Held<P>& h) {
  if constexpr (std::is_lvalue_reference_v<P> && !std::is_const_v<std::remove_reference_t<P>>) {
    if (h.made) return {nullptr, h.made, &typeid(Plain<P>), &typed_copy<Plain<P>>};
  }
  return View{};
}

// ---- the engine (engine.cpp) ----------------------------------------------------

/**
 * A place the not-implemented signal can jump back to (REPLAY.md "C++
 * objects and constructors", the signal), marked with setjmp. The jump back
 * is the way calibration chose for this view (REPLAY_JUMP_RESTORE, engine.cpp
 * on_signal).
 */
struct Env : SetjmpMark {
  unsigned gum_state = 0;
  std::thread::id thread;  // the thread that marked it, the only one that can come back to it
};

/**
 * Marks a place for the signal to come back to, as setjmp does: 0 now, and
 * nonzero when the signal comes back. Expand it in the function whose frame
 * stays alive while the code it protects runs, never in a helper that returns
 * first.
 */
#define REPLAY_SETJMP(env) REPLAY_MARK_SETJMP(env)
void push_env(Env* env);
void pop_env();
void save_gum(Env* env);     // frida-gum's invocation state; no-ops without interception
void restore_gum(Env* env);

/** How an intercepted call is handled. */
struct CallState {
  bool pass = true;  ///< not matched: an API's inside, init, teardown or Replay's own call
  int index = -1;    ///< its entry among the running record's calls
};
/** A hooked call, before it runs: its arguments as JSON (for reports) and as Views (null for none). */
CallState begin_call(const char* id, const void* self, const Json& args, bool ctor, const View* views);
void end_real(const CallState& call, const Ret& result, const void* self);
/** A real call threw: returns if it's the exception the recording expects, else fails. */
void end_real_exception(const CallState& call, const char* id, std::exception_ptr e);
/** A played-back call: throws its recorded exception, or returns its result form (null if none). */
const Json& end_played_back(const CallState& call);
/** A played-back call's value, if the recording writes one. */
const ValueEntry* played_value(const CallState& call);
/** Whether a played-back value is bound to a name, or is the result written as a call. */
bool played_binds(const CallState& call);
void played_bind(const CallState& call, const void* value, Copier copy);
/** How a played-back object is built: the `type` with `pargs` or `value`, or null for its default constructor. */
const ValueEntry* object_entry(const CallState& call);
/**
 * A played-back call's object: binds it, or waits for its copy or move.
 * `slot` is the caller's object when it came by value through a hidden
 * pointer.
 */
void played_object(const CallState& call, const Json& form, const void* object, bool reference, bool trivial,
                   const void* slot);
/** The recorded form of a matched call's out or in/out parameter `index`, or nullptr if it isn't one. */
const Json* out_form(const CallState& call, std::size_t index);
/** After a real call: checks out parameter `index` against `expected`, and binds its name. */
void out_real(const CallState& call, std::size_t index, const View& actual);
/** After a played-back call: the value to write into out parameter `index` (its `expected`), or null. */
const ValueEntry* out_played(const CallState& call, std::size_t index);
void out_bind(const CallState& call, std::size_t index, const void* value, Copier copy);
#ifdef REPLAY_INTERCEPT
/**
 * intercept.cpp: the hidden pointer to the caller's object, as the running
 * hooked call arrived with it in register `where` (an index of
 * abi::kRegisterNames, as result_where gives it).
 */
const void* return_slot(int where);
/**
 * intercept.cpp: whether the running hooked constructor, of `self`, was
 * called by a `new` expression (REPLAY.md "Constructions in calls"): `self`
 * is a pointer an operator new returned that nothing has been constructed
 * into yet (for a `new[]`, an address in what it returned), both were
 * entered with the same stack pointer, and the call instruction before the
 * constructor's return address calls one of its `n` variants in `ctors`,
 * directly or through an import stub. Returns 1 for a `new`, 2 for a
 * `new[]`'s element, and 0 for neither.
 */
int made_by_new(const void* self, void* const* ctors, std::size_t n);
/** Whether hooks pass calls straight through now: an API's inside, init, teardown or Replay's own call. */
bool passing();
#endif
/** A copy or move assignment of a type a recording copies or moves into a name. */
void assigned(bool move, const void* target, const void* source);
/** A copy or move construction of a type an argument copies or moves: the next matched call checks it. */
void constructed(bool move, const void* target, const void* source);
[[noreturn]] void unexpected_exception(const CallState& call, const char* id, std::exception_ptr e);
/** What an exception is, for a report: its type and message, as far as Replay can tell. */
std::string describe(std::exception_ptr e);

// ---- objects the harness constructs (REPLAY.md "Objects the harness constructs")

struct SlotBase {
  virtual ~SlotBase() = default;
};

template <class T>
class Slot : public SlotBase {
 public:
  template <class... A>
  T& construct(A&&... args) {  // the only way to construct T
    object_ = ::new (static_cast<void*>(storage_)) T(std::forward<A>(args)...);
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

/** A top-level call's parameters, kept until the end of the run so that its out parameters can be read. */
template <class... H>
struct Box : SlotBase {
  std::tuple<H...> held;
};

/** Keep a top-level object until the end of the run. */
void keep(std::unique_ptr<SlotBase> slot);

/**
 * A played-back object's entry: a B, as its recording builds it, returned as
 * a U, the class the function returns, which B is or derives from. So `type`
 * can name a class that can be built where the function returns an abstract
 * one (REPLAY.md "Returned objects").
 */
/**
 * A played-back smart pointer from the function the recording's `from` names
 * (REPLAY.md "Returned objects"), which `make` calls, so that it carries the
 * deleter that function gives: a `std::unique_ptr` with a custom deleter must
 * come so, and a `std::shared_ptr`, whose type never shows its deleter, may.
 */
template <class R>
ValueEntry from_value(const char* path, Plain<R> (*make)()) {
  ValueEntry v = value<R>(path, make, nullptr);
  v.from = true;
  return v;
}

/** Whether T is a `std::unique_ptr` with a deleter of its own. */
template <class T>
struct CustomDeleter : std::false_type {};
template <class U, class D>
struct CustomDeleter<std::unique_ptr<U, D>> : std::bool_constant<!std::is_same_v<D, std::default_delete<U>>> {};

template <class U, class B>
ValueEntry object_value(const char* path, Plain<B> (*make)()) {
  static_assert(std::is_same_v<Plain<U>, Plain<B>> || std::is_base_of_v<Plain<U>, Plain<B>>,
                "a played-back object's type must be the class returned or derive from it");
  ValueEntry v = value<B>(path, make, nullptr);
  v.make_object = [](const ValueEntry& e, std::unique_ptr<SlotBase>* kept) -> void* {
    using T = Plain<B>;
    auto made = reinterpret_cast<T (*)()>(e.make);
    Internal internal;  // Replay's own construction: a hooked constructor passes it through
    if (!kept) return static_cast<Plain<U>*>(new T(made()));
    auto slot = std::make_unique<Slot<T>>();
    T& obj = slot->emplace(made);
    *kept = std::move(slot);
    return static_cast<Plain<U>*>(&obj);
  };
  return v;
}

/** Builds a played-back object of type U in `storage`: from its entry, or with its default constructor. */
template <class U>
void build(void* storage, const ValueEntry* e, const char* id) {
  if constexpr (std::is_abstract_v<U>) {
    (void)storage;
    (void)e;
    fail_error("invalid_recording", std::string(id) + ": a played-back " + type_name(typeid(U)) +
                                        " is abstract; its `type` must name a class that can be built");
  } else if (e) {
    ::new (storage) U(make_value<U>(*e));
  } else if constexpr (std::is_default_constructible_v<U>) {
    Internal internal;
    ::new (storage) U();
  } else {
    fail_error("invalid_recording", std::string(id) + ": a played-back " + type_name(typeid(U)) +
                                        " needs \"pargs\" or \"value\", since it has no default constructor");
  }
}

/** The object a played-back call returns (REPLAY.md "Returned objects"). */
template <class R>
R played_back_object(const CallState& call, const Json& form, const char* id, const void* slot) {
  using T = Plain<R>;
  const ValueEntry* e = object_entry(call);
  if constexpr (is_pointer_like_v<R>) {
    // REPLAY.md's ownership table: a raw pointer borrows an object Replay
    // owns; a smart pointer owns one Replay built for it. `null` is a null
    // pointer.
    using U = typename PointerLike<T>::Pointee;
    if (form.kind == Json::Null) {
      if constexpr (std::is_default_constructible_v<T>) {
        return T();
      } else {  // a std::unique_ptr whose deleter is a pointer, which has no default; null, it's never called
        return T(nullptr, typename T::deleter_type());
      }
    }
    if constexpr (std::is_pointer_v<T>) {
      U* obj = nullptr;
      if (e && e->make_object) {  // of the class `type` names, which may derive from U
        std::unique_ptr<SlotBase> kept;
        obj = static_cast<U*>(e->make_object(*e, &kept));
        keep(std::move(kept));
      } else {
        auto kept = std::make_unique<Slot<U>>();
        build<U>(kept->storage(), e, id);
        obj = &kept->adopt();
        keep(std::move(kept));
      }
      played_object(call, form, obj, true, false, nullptr);
      return obj;
    } else if constexpr (CustomDeleter<T>::value) {
      // From the function that makes objects for its deleter, which Replay
      // calls for real, so the deleter frees what it expects.
      if (!e || !e->from)
        fail_error("invalid_recording", std::string(id) + ": a played-back " + type_name(typeid(T)) +
                                            " has a deleter of its own, so its object comes from the function `from` names");
      T made = make_value<T>(*e);
      played_object(call, form, made.get(), true, false, nullptr);
      return made;
    } else if (e && e->from) {
      // A smart pointer whose type shows no deleter of its own, as a
      // std::shared_ptr's never does, made by the function `from` names, so
      // that it carries the deleter that function gives (tentative, the user:
      // "Not sure but try it for now").
      T made = make_value<T>(*e);
      played_object(call, form, made.get(), true, false, nullptr);
      return made;
    } else {
      U* obj = nullptr;
      if (e && e->make_object) {
        obj = static_cast<U*>(e->make_object(*e, nullptr));  // with `new`, for the smart pointer to own
      } else {
        void* storage = ::operator new(sizeof(U));  // as `new U`, so the smart pointer's delete matches
        build<U>(storage, e, id);
        obj = std::launder(static_cast<U*>(storage));
      }
      played_object(call, form, obj, true, false, nullptr);
      return T(obj);
    }
  } else if constexpr (std::is_reference_v<R>) {
    T* obj = nullptr;  // Replay owns it; the code under test borrows it
    if (e && e->make_object) {
      std::unique_ptr<SlotBase> kept;
      obj = static_cast<T*>(e->make_object(*e, &kept));
      keep(std::move(kept));
    } else {
      auto kept = std::make_unique<Slot<T>>();
      build<T>(kept->storage(), e, id);
      obj = &kept->adopt();
      keep(std::move(kept));
    }
    played_object(call, form, obj, true, std::is_trivially_copyable_v<T>, nullptr);
    return *obj;
  } else {
    Slot<T> made;  // moved into the caller's return value, then destroyed
    build<T>(made.storage(), e, id);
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

/**
 * A check, before the first record (implementation view), that a fact
 * calibration measured on its probe classes holds for one of the recording's
 * own types: `key` names the type and the fact, so that each is checked once;
 * `run` returns "" when it holds, else what didn't.
 */
struct FactCheck {
  std::string key;
  std::function<std::string()> run;
};

struct Entry {
  std::string id;   ///< full function identifier, as in the recording
  std::string new_id;  ///< hooked constructor: its `new T::T(...)` identifier, when the recording names it
  std::string new_array_id;  ///< hooked constructor: its `new[] T::T(...)` identifier, when the recording names it
  std::string cls;  ///< the class it belongs to
  bool ctor = false;
  bool free = false;  ///< a free function or a static member: called with no receiver
  /** Constructor or hooked member function: typeid(void (*)(A...)), to find its symbol. */
  const std::type_info* params = nullptr;
  bool method_const = false;                                     ///< hooked member function: const-qualified
  std::function<void*(const Args&, std::string&)> construct;     ///< top-level constructor
  std::function<Ret(void*, const Args&, std::string&)> call;     ///< top-level method, or a check
  bool hooked = false;                                           ///< intercepted (implementation view)
  bool optional = false;                                         ///< a hook that may find nothing to patch
  void* target = nullptr;                                        ///< method's code
  void* replacement = nullptr;                                   ///< its hook
  void** original = nullptr;                                     ///< where frida-gum puts the trampoline
  std::vector<CtorVariant> ctor_hooks;                           ///< hooked constructor: hook per variant
  /** Hooked: its by-value parameter types that calibration didn't settle how this toolchain passes, if any. */
  std::string unsettled;
  /** Hooked: calibration's facts its hook relies on, checked on its own types before the first record. */
  std::vector<FactCheck> fact_checks;
};

struct MemberEntry {
  std::string cls;     ///< owning class
  std::string member;  ///< member name
  std::function<const void*(const void*)> address;  ///< member address from the owner's
};

struct SymbolMap {
  std::vector<Entry> entries;
  std::vector<MemberEntry> members;
  std::vector<ValueEntry> values;
  std::vector<ExceptionEntry> exceptions;
};

/** The map, with each type's assignment and copy-constructor hooks spliced into its entries. */
inline SymbolMap make_map(std::vector<Entry> entries, std::vector<MemberEntry> members,
                          std::vector<ValueEntry> values, std::vector<ExceptionEntry> exceptions,
                          std::initializer_list<std::vector<Entry>> assignments = {}) {
  for (const auto& group : assignments) entries.insert(entries.end(), group.begin(), group.end());
  return {std::move(entries), std::move(members), std::move(values), std::move(exceptions)};
}

template <class P, std::size_t... I>
bool fill_all(std::tuple<Held<std::tuple_element_t<I, P>>...>& held, const Args& args, std::string& err,
              std::index_sequence<I...>) {
  if (args.size() != sizeof...(I)) {
    err = "expects " + std::to_string(sizeof...(I)) + " arguments, the recording gives " + std::to_string(args.size());
    return false;
  }
  return (std::get<I>(held).fill(args[I], err) && ... && true);
}

template <auto P, std::size_t... I>
Ret call_with(void* self, const Args& args, std::string& err, std::index_sequence<I...> seq) {
  using Tr = Traits<decltype(P)>;
  using C = typename Tr::Class;
  using R = typename Tr::Ret;
  using Params = typename Tr::Params;
  auto box = std::make_unique<Box<Held<std::tuple_element_t<I, Params>>...>>();
  auto& held = box->held;
  if (!fill_all<Params>(held, args, err, seq)) return Ret{};
  auto invoke = [&]() -> R {
    if constexpr (std::is_void_v<C>) {  // a free function: no receiver
      (void)self;
      return P(std::get<I>(held).pass()...);
    } else {
      return (static_cast<C*>(self)->*P)(std::get<I>(held).pass()...);
    }
  };
  Ret ret;
  if constexpr (std::is_void_v<R>) {
    invoke();
  } else if constexpr (std::is_reference_v<R>) {
    R r = invoke();
    ret = ret_of<R>(r);
  } else {
    auto slot = std::make_unique<Slot<R>>();  // Replay owns it, built straight from the call
    R& made = slot->emplace(invoke);
    keep(std::move(slot));
    ret = ret_of<R>(made);
  }
  ret.outs = {out_view<std::tuple_element_t<I, Params>>(std::get<I>(held))...};
  keep(std::move(box));
  return ret;
}

/** A top-level method or free function, or a function a check calls. */
template <auto P>
Entry method(const char* id, const char* cls) {
  Entry e;
  e.id = id;
  e.cls = cls;
  e.free = std::is_void_v<typename Traits<decltype(P)>::Class>;
  e.target = code_address(P);
  e.call = [](void* self, const Args& args, std::string& err) {
    return call_with<P>(self, args, err,
                        std::make_index_sequence<std::tuple_size_v<typename Traits<decltype(P)>::Params>>{});
  };
  return e;
}

template <class C, class... A, std::size_t... I>
void* construct_with(const Args& args, std::string& err, std::index_sequence<I...> seq) {
  using Params = std::tuple<A...>;
  auto box = std::make_unique<Box<Held<A>...>>();
  auto& held = box->held;
  if (!fill_all<Params>(held, args, err, seq)) return nullptr;
  auto slot = std::make_unique<Slot<C>>();
  C& obj = slot->construct(std::get<I>(held).pass()...);
  keep(std::move(slot));
  keep(std::move(box));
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

// Where calibration found that a call within a file can arrive without the
// ABI's stack alignment (GCC before 9, or with -fipa-stack-alignment), every
// hook realigns its stack on entry, since it may be called that way and
// needs the ABI's alignment itself.
#if REPLAY_REALIGN_HOOKS
#define REPLAY_HOOK_ENTRY __attribute__((force_align_arg_pointer))
#else
#define REPLAY_HOOK_ENTRY
#endif

/**
 * Where a T returned by value by a member function (`member`) or by a free
 * one arrives, as calibration measured it for classes of T's key and size
 * (replay_abi.hpp): the index of the register a pointer to the caller's own
 * object comes in; abi::kNoPointer when none does, since the result comes back
 * in registers or through a temporary the caller copies; or abi::kUnsettled
 * when calibration couldn't tell, as where classes of that key and size come
 * back one way when their members are all floating point and another way when
 * they aren't. A result that doesn't come through a pointer Replay knows of is
 * bound at its first use (REPLAY.md "C++ objects and constructors").
 */
template <class T>
int result_where(bool member) {
  return calibration::result_where[member ? 0 : 1][abi::key_v<T>][abi::size_index(sizeof(T))];
}

/** Whether a hook reads where an R it returns lands (run_hooked): a class returned by value, not a value Replay writes. */
template <class R>
constexpr bool class_by_value_v = !std::is_void_v<R> && !std::is_reference_v<R> && !writable_v<R> &&
                                  !is_pointer_like_v<R> && std::is_class_v<Plain<R>>;

// ---- calibration's facts, checked on the recording's own types --------------------
//
// Calibration measures where a class returned by value arrives on probe
// classes, keyed by what C++'s traits show of a class and its size; a class
// the traits can't tell apart from them, such as arm64's of doubles, could
// still arrive another way. So before the first record, Replay calls a probe
// of each class the hooks will return by value, built as the code under test
// builds one, `T local = f();`, and checks that the register calibration
// gives for the class's kind and size holds a pointer to `local` as the call
// arrives. The probe never returns: it jumps back as soon as it's entered, so
// no object of the code's is made, and none of its code runs.

/**
 * intercept.cpp: makes `call()`, which calls the probe at `code`, the probe
 * jumping back (fact_back) once entered, and gives the registers that call
 * arrived with, as abi::kRegisterNames orders them, and if asked its first
 * integer argument. False when the call wasn't seen.
 */
bool fact_registers(void* code, void (*call)(), unsigned long long* regs, unsigned long long* first = nullptr);
/** intercept.cpp: back to fact_registers from a probe, the way calibration chose for the signal. */
[[noreturn]] void fact_back();

inline const void* fact_local = nullptr;  ///< the caller's object a probe's result is for

#define REPLAY_FACT_PARAMS long long, long long, long long, long long, long long, long long, long long, long long
#define REPLAY_FACT_ARGS 1, 2, 3, 4, 5, 6, 7, 8

/** A member function returning T by value, as a probe; eight known arguments, as calibration's probes take. */
template <class T>
struct FactHost {
  REPLAY_NOINLINE T member(REPLAY_FACT_PARAMS) { fact_back(); }
};

/** A free function returning T by value, as a probe. */
template <class T>
REPLAY_NOINLINE T fact_free(REPLAY_FACT_PARAMS) {
  fact_back();
}

// The caller's object's address is taken in its own initializer, before the
// call, which builds the result there when a pointer to it is passed.
template <class T>
REPLAY_NOINLINE void fact_call_member() {
  FactHost<T> host;
  T local = ((void)(fact_local = &local), host.member(REPLAY_FACT_ARGS));
  (void)local;
}

template <class T>
REPLAY_NOINLINE void fact_call_free() {
  T local = ((void)(fact_local = &local), fact_free<T>(REPLAY_FACT_ARGS));
  (void)local;
}

/** "" when calibration's fact for where a T returned by value lands holds for T itself, else what didn't. */
template <class T>
std::string result_fact_problem(bool member) {
  int where = result_where<T>(member);
  if (where < 0) return "";  // no pointer, or unsettled: bound at its first use, so there's no register to check
  unsigned long long regs[abi::kRegisterCount] = {};
  bool seen = member ? fact_registers(code_address(&FactHost<T>::member), &fact_call_member<T>, regs)
                     : fact_registers(code_address(&fact_free<T>), &fact_call_free<T>, regs);
  std::string what = type_name(typeid(T)) + ", returned by value from a " + (member ? "member" : "free") + " function";
  if (!seen) return what + ": the probe's call wasn't seen";
  if (regs[where] == static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(fact_local))) return "";
  return what + ", comes with a pointer to the caller's object in " + abi::kRegisterNames[where] +
         ", as calibration measured for classes of its kind and size, but for " + type_name(typeid(T)) +
         " itself the pointer isn't there";
}

/** The check of where a hook's by-value class result lands, for a function returning R. */
template <class R>
FactCheck result_fact_check(bool member) {
  using T = Plain<R>;
  return {std::string("result ") + (member ? "member " : "free ") + typeid(T).name(),
          [member] { return result_fact_problem<T>(member); }};
}

/** After a matched call, out parameter `index`: checked when the call was real, written when played back. */
template <class P, class V>
void after_param(const CallState& call, std::size_t index, bool real, V& v) {
  if constexpr (std::is_lvalue_reference_v<P> && !std::is_const_v<std::remove_reference_t<P>>) {
    using T = Plain<P>;
    if (!out_form(call, index)) return;
    if (real) {
      out_real(call, index, view_of<P>(v));
      return;
    }
    const ValueEntry* e = out_played(call, index);
    if (!e) return;
    if constexpr (std::is_copy_assignable_v<T> || std::is_move_assignable_v<T>) {
      v = make_value<T>(*e);
      out_bind(call, index, &v, &typed_copy<T>);
    } else {
      fail_error("invalid_recording", "an out parameter of type " + type_name(typeid(T)) + " can't be assigned to");
    }
  } else {
    (void)call, (void)index, (void)real, (void)v;
  }
}

template <class... P, class... V>
void after_params(const CallState& call, bool real, V&... v) {
  std::size_t index = 0;
  (after_param<P>(call, index++, real, v), ...);
  (void)index;
}

/** A played-back call's result, when the recording writes it as a value. */
template <class R>
R played_value_of(const CallState& call, const ValueEntry& e) {
  using T = Plain<R>;
  if constexpr (std::is_abstract_v<T>) {
    (void)call;
    fail_error("invalid_recording", e.path + ": a value of an abstract type can't be made");
  } else {
    if (played_binds(call)) {
      T bound = make_value<T>(e);  // a second, equal value for the name; the first goes to the caller
      played_bind(call, &bound, &typed_copy<T>);
    }
    if constexpr (std::is_reference_v<R>) {
      auto kept = std::make_unique<Slot<T>>();  // Replay owns the value; the caller gets a reference to it
      T& made = kept->emplace([&] { return make_value<T>(e); });
      keep(std::move(kept));
      return made;
    } else {
      return make_value<T>(e);
    }
  }
}

/**
 * One matched call: run it for real, or play it back when it raises the
 * signal. `after` handles its out parameters. A class returned by value
 * through a hidden pointer lands in the caller's object, which the hook's own
 * copy of the result isn't unless the compiler applied NRVO, so the pointer is
 * read as the call arrived (REPLAY.md "C++ objects and constructors").
 */
template <class R, class F, class G>
R run_hooked(const char* id, const void* self, const Json& args, const View* views, F&& original, G&& after) {
  const void* slot = nullptr;
  if constexpr (!std::is_void_v<R> && !std::is_reference_v<R> && !writable_v<R> && !is_pointer_like_v<R> &&
                std::is_class_v<Plain<R>>) {
    int where = result_where<Plain<R>>(self != nullptr);  // no receiver: a free function or a static member
    if (where >= 0) slot = return_slot(where);
  }
  CallState call = begin_call(id, self, args, false, views);
  if (call.pass) return original();
  Env env;
  save_gum(&env);
  push_env(&env);
  if (REPLAY_SETJMP(env) == 0) {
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
    } catch (...) {
      std::exception_ptr e = std::current_exception();
      pop_env();
      restore_gum(&env);  // the exception skipped the leave bookkeeping of any hooks it passed
      end_real_exception(call, id, e);
      std::rethrow_exception(e);  // the exception the recording expects: on to the code under test
    }
  }
  pop_env();
  restore_gum(&env);
  const Json& form = end_played_back(call);
  after(call, false);
  if constexpr (std::is_void_v<R>) {
    (void)form;
    return;
  } else {
    if (const ValueEntry* v = played_value(call)) return played_value_of<R>(call, *v);
    if constexpr (std::is_class_v<Plain<R>> || is_pointer_like_v<R> || std::is_reference_v<R>)
      return played_back_object<R>(call, form, id, slot);
    else
      return Plain<R>{};  // a value the recording doesn't write, such as null
  }
}

/**
 * How a hook takes a by-value parameter of type A, so that it passes the
 * caller's own object on rather than making another (REPLAY.md "C++ objects
 * and constructors"): 0 as declared; 1 as a reference, where a pointer to the
 * caller's copy comes in its place, which is the same in the ABI; 2 as its
 * bytes, where the object itself comes though copying or destroying it isn't
 * trivial; -1 not settled. A class whose copy and destruction are trivial is
 * taken as declared, since passing it on is copying its bytes; any other one
 * as calibration measured classes of its key and size to come (MSVC passes
 * one of 1, 2, 4 or 8 bytes whose copy and move constructors are trivial in a
 * register even when its destructor isn't).
 */
template <class A>
constexpr int arg_mode() {
  if constexpr (std::is_reference_v<A> || !std::is_class_v<Plain<A>> || writable_v<A> || is_pointer_like_v<A>) {
    return 0;
  } else {
    using T = Plain<A>;
    if constexpr (abi::trivial_ctors_v<T>() && std::is_trivially_destructible_v<T>) {
      return 0;
    } else {
      constexpr signed char how = calibration::by_address[abi::key_v<T>][abi::size_index(sizeof(T))];
      if (how == abi::kByAddress) return 1;
      if (how == abi::kInPlace) return 2;
      // Not settled: classes of this kind and size came different ways, as by
      // their members. One whose copy and move constructors are trivial is
      // taken as its bytes, as one of bytes comes, and Replay checks this very
      // class before the first record (arg_fact_problem); any other is -1.
      return abi::trivial_ctors_v<T>() ? 2 : -1;
    }
  }
}

/** Whether calibration settled how classes of T's kind and size come by value. */
template <class T>
constexpr bool arg_settled_v() {
  return calibration::by_address[abi::key_v<T>][abi::size_index(sizeof(T))] != abi::kArgUnsettled;
}

/** Whether a hook takes the parameter as a reference: it comes by address, or isn't settled (Replay then refuses to run). */
template <class A>
constexpr bool indirect_v() {
  return arg_mode<A>() == 1 || arg_mode<A>() == -1;
}

/**
 * Whether a hook takes the parameter as its bytes: the object comes itself,
 * in registers, though copying or destroying it isn't trivial. The hook passes
 * its bytes on unchanged as a stand-in of the same size, so no second object
 * is made or destroyed; the function called destroys it where the function
 * called destroys its by-value arguments, or, when the call is played back,
 * the hook does.
 */
template <class A>
constexpr bool passed_bits_v() {
  return arg_mode<A>() == 2;
}

/** The by-value parameter types of a hooked function that calibration didn't settle how this toolchain passes. */
template <class Params>
struct Unsettled;
template <class... A>
struct Unsettled<std::tuple<A...>> {
  static std::string names() {
    std::string out;
    ((arg_mode<A>() == -1 ? (void)(out += (out.empty() ? "" : ", ") + type_name(typeid(Plain<A>))) : (void)0), ...);
    return out;
  }
};

/** The bytes of a by-value argument a hook passes on unchanged: trivially copyable, so the ABI passes it alike. */
template <class T>
struct alignas(T) Bits {
  unsigned char bytes[sizeof(T)];
};

/**
 * A hook's parameter for a parameter of type A. A class template, not an
 * alias: MSVC 19.52 expands an alias template that calls a constexpr function
 * template with another template's pack, so Hook's specialization instantiated
 * second failed (error C3528; Developer Community 11199394).
 */
template <class A>
struct HookParamOf {
  using type = std::conditional_t<indirect_v<A>(), Plain<A>&, std::conditional_t<passed_bits_v<A>(), Bits<Plain<A>>, A>>;
};

/** A hook's parameter as the parameter it stands for: the object a stand-in's bytes are. */
template <class A, class V>
decltype(auto) param_of(V& v) {
  if constexpr (passed_bits_v<A>())
    return *std::launder(reinterpret_cast<Plain<A>*>(&v));
  else
    return (v);
}

template <class A, class V>
void destroy_one(V& v) {
  if constexpr (indirect_v<A>() || passed_bits_v<A>())
    v.~V();
  else
    (void)v;
}

/**
 * Where the function called destroys its by-value arguments (MSVC's ABI, as
 * calibration measured), a played-back call's hook does, since the function
 * doesn't run.
 */
template <class... A, class... V>
void destroy_played_back(V&... v) {
#if REPLAY_CALLEE_DESTROYS
  (destroy_one<A>(v), ...);
#else
  ((void)v, ...);
#endif
}

// ---- calibration's facts on the recording's own by-value argument types ------------
//
// A class whose copy and move constructors are trivial can come by value in
// registers, and the hook takes it as calibration measured for classes of its
// kind and size: by address, or as its bytes. Before the first record Replay
// passes each such class the hooks take to a probe and sees how it arrives.
// The argument is made of bytes, not built: its copy is trivial, so passing it
// copies the bytes, and the probe only notes where its parameter is and jumps
// back, so the class's destructor never runs. None of its code runs.

inline const void* fact_param = nullptr;  ///< where a probe's by-value parameter is, as the probe sees it

/** A probe taking a T by value: it notes where its parameter is and jumps back, so it's never destroyed. */
template <class T>
REPLAY_NOINLINE void fact_take(T p) {
  fact_param = std::addressof(p);
  fact_back();
}

/** A byte a probe's argument is filled with, so that its bytes can be told in a register. */
constexpr unsigned char kFactPattern = 0x5A;

template <class T>
REPLAY_NOINLINE void fact_call_take() {
  alignas(T) unsigned char bytes[sizeof(T)];
  std::memset(bytes, kFactPattern, sizeof bytes);
  fact_take<T>(*std::launder(reinterpret_cast<T*>(bytes)));
}

/** "" when a T taken by value arrives as the hook takes it, else what didn't. */
template <class A>
std::string arg_fact_problem() {
  using T = Plain<A>;
  unsigned long long regs[abi::kRegisterCount] = {}, first = 0;
  std::string what = type_name(typeid(T)) + ", taken by value,";
  fact_param = nullptr;
  if (!fact_registers(code_address(&fact_take<T>), &fact_call_take<T>, regs, &first) || !fact_param)
    return what + " wasn't seen arriving at its probe";
  bool in_place = true;  // the first argument register holds its bytes
  for (std::size_t k = 0; k < sizeof(T) && k < 8; ++k) in_place = in_place && ((first >> (8 * k)) & 0xFF) == kFactPattern;
  // Or it holds the address of the copy the probe's parameter is. The copy
  // can't be read once the probe has jumped back, its frame being gone, so
  // the addresses are compared, as calibration's own probes do.
  bool by_address = !in_place && first == static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(fact_param));
  constexpr int mode = arg_mode<A>();
  if ((mode == 2 && in_place) || (mode == 1 && by_address)) return "";
  std::string came = in_place ? "in registers, as its bytes" : by_address ? "by address"
                                                                         : "another way, as in floating-point registers";
  std::string hook = mode == 1 ? "by address" : "as its bytes";
  std::string why = arg_settled_v<T>() ? "as calibration measured classes of its kind and size to come"
                                       : "as one of bytes comes, since calibration found classes of its kind and size "
                                         "coming different ways";
  return what + " comes " + came + ", but a hook takes it " + hook + ", " + why +
         ", so a function taking it can't be hooked";
}

template <class A>
void add_arg_check(std::vector<FactCheck>& out) {
  using T = Plain<A>;
  if constexpr (!std::is_reference_v<A> && std::is_class_v<T> && !writable_v<A> && !is_pointer_like_v<A>) {
    if constexpr (abi::trivial_ctors_v<T>() && (arg_mode<A>() == 1 || arg_mode<A>() == 2))
      out.push_back({std::string("arg ") + typeid(T).name(), [] { return arg_fact_problem<A>(); }});
  }
}

/** The checks of how a hook's by-value class parameters arrive, for a function taking these. */
template <class Params>
struct ArgFactChecks;
template <class... A>
struct ArgFactChecks<std::tuple<A...>> {
  static void add(std::vector<FactCheck>& out) {
    (add_arg_check<A>(out), ...);
    (void)out;
  }
};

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

  REPLAY_HOOK_ENTRY R replacement(typename HookParamOf<A>::type... a) {
    const std::array<View, sizeof...(A) + 1> views{view_of<A>(param_of<A>(a))..., View{}};
    return run_hooked<R>(
        id, this, args_json(param_of<A>(a)...), views.data(),
        [&]() -> R { return call_original(static_cast<typename HookParamOf<A>::type&&>(a)...); },
        [&](const CallState& call, bool real) {
          after_params<A...>(call, real, param_of<A>(a)...);
          if (!real) destroy_played_back<A...>(param_of<A>(a)...);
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

  REPLAY_HOOK_ENTRY R replacement(typename HookParamOf<A>::type... a) const {
    const std::array<View, sizeof...(A) + 1> views{view_of<A>(param_of<A>(a))..., View{}};
    return run_hooked<R>(
        id, this, args_json(param_of<A>(a)...), views.data(),
        [&]() -> R { return call_original(static_cast<typename HookParamOf<A>::type&&>(a)...); },
        [&](const CallState& call, bool real) {
          after_params<A...>(call, real, param_of<A>(a)...);
          if (!real) destroy_played_back<A...>(param_of<A>(a)...);
        });
  }
};

/** A free function or a static member: the hook has no receiver. */
template <auto P, class R, class... A>
struct Hook<P, R (*)(A...)> {
  static inline const char* id = nullptr;
  static inline R (*original)(typename HookParamOf<A>::type...) = nullptr;

  REPLAY_HOOK_ENTRY static R replacement(typename HookParamOf<A>::type... a) {
    const std::array<View, sizeof...(A) + 1> views{view_of<A>(param_of<A>(a))..., View{}};
    return run_hooked<R>(
        id, nullptr, args_json(param_of<A>(a)...), views.data(),
        [&]() -> R { return original(static_cast<typename HookParamOf<A>::type&&>(a)...); },
        [&](const CallState& call, bool real) {
          after_params<A...>(call, real, param_of<A>(a)...);
          if (!real) destroy_played_back<A...>(param_of<A>(a)...);
        });
  }
};

/** A hooked method or free function; it can be a top-level call too. */
template <auto P>
Entry hooked_method(const char* id, const char* cls) {
  using H = Hook<P>;
  H::id = id;
  Entry e = method<P>(id, cls);
  e.hooked = true;
  // A free function's code is its pointer. A member function's is found by
  // its symbol when the hooks are installed, since a pointer to a virtual one
  // holds a vtable offset (Itanium) or a thunk's address (MSVC), not its code.
  e.target = code_address(P);
  if (!e.free) {
    e.params = &typeid(typename FnPtrOf<typename Traits<decltype(P)>::Params>::type);
    e.method_const = IsConstMember<decltype(P)>::value;
  }
  e.replacement = code_address(&H::replacement);
  e.original = reinterpret_cast<void**>(&H::original);
  e.unsettled = Unsettled<typename Traits<decltype(P)>::Params>::names();
  using R = typename Traits<decltype(P)>::Ret;
  if constexpr (class_by_value_v<R>) e.fact_checks.push_back(result_fact_check<R>(!e.free));
  ArgFactChecks<typename Traits<decltype(P)>::Params>::add(e.fact_checks);
  return e;
}

/** The code of each variant of a constructor, as hooked: a call to any of them is a call to it. */
template <class C, class... A>
struct CtorTargets {
  static inline void* addrs[4] = {};
};

/**
 * One hook per constructor variant found (Itanium C1/C2 may both exist). A
 * `new T(...)`, a `new T[n]`'s elements and a plain construction reach the
 * same constructor; the hook tells them apart, and a form the recording
 * doesn't name runs unmatched.
 */
template <class C, int K, class... A>
struct CtorHook {
  static inline const char* id = nullptr;            ///< the plain form's identifier, if the recording names it
  static inline const char* new_id = nullptr;        ///< the `new` form's, if the recording names it
  static inline const char* new_array_id = nullptr;  ///< the `new[]` form's, if the recording names it
#ifdef REPLAY_MEMBER_ORIGINAL
  static inline void* (CtorHook::*original)(typename HookParamOf<A>::type...) = nullptr;
  void call_original(typename HookParamOf<A>::type... a) {
    (this->*original)(static_cast<typename HookParamOf<A>::type&&>(a)...);
  }
#else
  static inline void (*original)(CtorHook*, typename HookParamOf<A>::type...) = nullptr;
  void call_original(typename HookParamOf<A>::type... a) {
    original(this, static_cast<typename HookParamOf<A>::type&&>(a)...);
  }
#endif

  // By-value arguments are passed on as they came, as for a method's hook.
  REPLAY_HOOK_ENTRY void* replacement(typename HookParamOf<A>::type... a) {
    void* self = this;
    const char* chosen = nullptr;
    if (!passing()) {
      int kind = new_id || new_array_id ? made_by_new(self, CtorTargets<C, A...>::addrs, 4) : 0;
      chosen = kind == 1 ? new_id : kind == 2 ? new_array_id : id;
    }
    if (!chosen) {  // not matched: an API's inside, Replay's own, or a form the recording doesn't name
      call_original(static_cast<typename HookParamOf<A>::type&&>(a)...);
      return self;
    }
    const std::array<View, sizeof...(A) + 1> views{view_of<A>(param_of<A>(a))..., View{}};
    CallState call = begin_call(chosen, self, args_json(param_of<A>(a)...), true, views.data());
    call_original(static_cast<typename HookParamOf<A>::type&&>(a)...);  // constructors always run for real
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

  REPLAY_HOOK_ENTRY void* replacement(Source other) {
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
CtorVariant ctor_hook(const char* id, const char* new_id, const char* new_array_id) {
  using H = CtorHook<C, K, A...>;
  H::id = id;
  H::new_id = new_id;
  H::new_array_id = new_array_id;
  return {code_address(&H::replacement), reinterpret_cast<void**>(&H::original), &CtorTargets<C, A...>::addrs[K]};
}

/**
 * A hooked constructor; it can be a top-level call too. `new_id` and
 * `new_array_id` name its `new T::T(...)` and `new[] T::T(...)` forms, when
 * the recording does; `plain` says whether the recording names the plain
 * form too.
 */
template <class C, class... A>
Entry hooked_constructor(const char* id, const char* cls, const char* new_id = "", bool plain = true,
                         const char* new_array_id = "") {
  Entry e = constructor<C, A...>(id, cls);
  e.hooked = true;
  e.new_id = new_id;
  e.new_array_id = new_array_id;
  const char* plain_id = plain ? id : nullptr;
  const char* new_form = *new_id ? new_id : nullptr;
  const char* new_array_form = *new_array_id ? new_array_id : nullptr;
  e.ctor_hooks = {ctor_hook<C, 0, A...>(plain_id, new_form, new_array_form),
                  ctor_hook<C, 1, A...>(plain_id, new_form, new_array_form),
                  ctor_hook<C, 2, A...>(plain_id, new_form, new_array_form),
                  ctor_hook<C, 3, A...>(plain_id, new_form, new_array_form)};
  e.unsettled = Unsettled<std::tuple<A...>>::names();
  ArgFactChecks<std::tuple<A...>>::add(e.fact_checks);
  return e;
}

/** A copy (Move false) or move (Move true) assignment operator of T: confirms a declared copy or move. */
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

  REPLAY_HOOK_ENTRY T& replacement(Source other) {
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
 * that Replay sees a declared copy or move happen. A trivially copyable type has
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
