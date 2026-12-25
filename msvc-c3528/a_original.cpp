// a: the proof's pattern, reduced: an alias template expanded over the pack
// of a partial specialization on a const member function pointer.
#include <type_traits>

template <class A>
constexpr bool indirect() { return std::is_class_v<A>; }

template <class A>
using Param = std::conditional_t<indirect<A>(), A&, A>;

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...)> {
  static inline R (Hook::*original)(Param<A>...) = nullptr;
};

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline R (Hook::*original)(Param<A>...) const = nullptr;
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() { return Hook<&S::get>::original == nullptr && Hook<&S::set>::original == nullptr ? 0 : 1; }
