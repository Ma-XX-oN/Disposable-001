// c: as a, with the alias conditional on a trait rather than a constexpr function.
#include <type_traits>

template <class A>
using Param = std::conditional_t<std::is_class_v<A>, A&, A>;

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline R (Hook::*original)(Param<A>...) const = nullptr;
};

struct S {
  int get(int) const;
};

int main() { return Hook<&S::get>::original == nullptr ? 0 : 1; }
