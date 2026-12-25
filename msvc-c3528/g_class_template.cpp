// g: as a, with the type named through a class template instead of an alias
// (the workaround).
#include <type_traits>

template <class A>
constexpr bool indirect() { return std::is_class_v<A>; }

template <class A>
struct ParamOf {
  using type = std::conditional_t<indirect<A>(), A&, A>;
};

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline R (Hook::*original)(typename ParamOf<A>::type...) const = nullptr;
};

struct S {
  int get(int) const;
};

int main() { return Hook<&S::get>::original == nullptr ? 0 : 1; }
