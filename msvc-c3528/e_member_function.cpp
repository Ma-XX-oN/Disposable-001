// e: as a, with the alias in a member function's parameters instead of a data member's type.
#include <type_traits>

template <class A>
constexpr bool indirect() { return std::is_class_v<A>; }

template <class A>
using Param = std::conditional_t<indirect<A>(), A&, A>;

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  R call(Param<A>...) const { return R(); }
};

struct S {
  int get(int) const;
};

int main() { return Hook<&S::get>().call(1); }
