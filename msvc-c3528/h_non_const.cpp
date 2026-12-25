// h: as a, but only the non-const specialization, on a non-const member function.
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

struct S {
  int get(int);
};

int main() { return Hook<&S::get>::original == nullptr ? 0 : 1; }
