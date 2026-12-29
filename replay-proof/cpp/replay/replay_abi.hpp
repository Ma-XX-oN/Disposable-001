// What Replay can see of a class that a hooked function takes or returns by
// value, and the key the calibration's facts are measured and looked up by
// (REPLAY.md "C++ objects and constructors", calibration). The calibration
// program (calibrate.cpp) measures, for classes of each key and size, where a
// result arrives and how an argument comes; the engine looks a class's key and
// size up in what it measured, instead of in rules written per toolchain.

#pragma once

#include <cstddef>
#include <type_traits>

namespace replay::abi {

/**
 * A union's defaulted copy (move) constructor is deleted when its member's
 * isn't trivial, whatever the member's destructor. MSVC's own traits, even
 * `__has_trivial_copy`, count the destructor, so this probe asks instead.
 */
template <class T>
union CtorProbe {
  T t;
  ~CtorProbe() {}
};

/** Whether T's copy and move constructors, those it has, are all trivial, and it has one. */
template <class T>
constexpr bool trivial_ctors_v() {
  return (!std::is_copy_constructible_v<T> || std::is_copy_constructible_v<CtorProbe<T>>) &&
         (!std::is_move_constructible_v<T> || std::is_move_constructible_v<CtorProbe<T>>) &&
         (std::is_copy_constructible_v<CtorProbe<T>> || std::is_move_constructible_v<CtorProbe<T>>);
}

/** The traits a key is made of, one bit each. */
enum : int {
  kAggregate = 1,
  kTriviallyCopyable = 2,
  kTrivialCtors = 4,  ///< its copy and move constructors are trivial (trivial_ctors_v)
  kTriviallyDestructible = 8,
  kTriviallyCopyAssignable = 16,
  kKeys = 32
};

/** A class's key: which of the traits above it has. */
template <class T>
constexpr int key_v = (std::is_aggregate_v<T> ? kAggregate : 0) |
                      (std::is_trivially_copyable_v<T> ? kTriviallyCopyable : 0) |
                      (trivial_ctors_v<T>() ? kTrivialCtors : 0) |
                      (std::is_trivially_destructible_v<T> ? kTriviallyDestructible : 0) |
                      (std::is_trivially_copy_assignable_v<T> ? kTriviallyCopyAssignable : 0);

/** Sizes are measured one by one from 1 to 72 bytes, and larger ones together, as the last index. */
constexpr int kSizes = 73;
constexpr int size_index(std::size_t n) { return n <= 72 ? static_cast<int>(n) - 1 : 72; }

/**
 * Where a class returned by value arrives, when a pointer to the caller's own
 * object doesn't come in a register (an index of kRegisterNames).
 */
constexpr signed char kNoPointer = -1;  ///< it comes back in registers, or through a temporary the caller copies
constexpr signed char kUnsettled = -2;  ///< not measured, or classes of one key and size differ by a trait Replay can't see

/** How a hook takes a by-value argument of a class (arg_mode in replay_detail.hpp). */
constexpr signed char kByAddress = 1;  ///< a pointer to the caller's copy comes in its place
constexpr signed char kInPlace = 0;    ///< the object itself comes, in registers or on the stack
constexpr signed char kArgUnsettled = -1;

/** The registers a hidden result pointer can arrive in, by the names calibrate.py writes. */
#if defined(__x86_64__) || defined(_M_X64)
inline constexpr const char* kRegisterNames[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
#elif defined(__aarch64__) || defined(_M_ARM64)
inline constexpr const char* kRegisterNames[] = {"x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8"};
#else
inline constexpr const char* kRegisterNames[] = {"none"};
#endif
constexpr int kRegisterCount = static_cast<int>(sizeof kRegisterNames / sizeof kRegisterNames[0]);

}  // namespace replay::abi
