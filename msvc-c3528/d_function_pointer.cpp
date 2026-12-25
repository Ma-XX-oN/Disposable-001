// d: as a, with a plain function pointer instead of a pointer to member.
#include <type_traits>

template <class A>
constexpr bool indirect() { return std::is_class_v<A>; }

template <class A>
using Param = std::conditional_t<indirect<A>(), A&, A>;

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline R (*original)(Param<A>...) = nullptr;
};

struct S {
  int get(int) const;
};

int main() { return Hook<&S::get>::original == nullptr ? 0 : 1; }
