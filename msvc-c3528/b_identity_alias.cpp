// b: as a, with the alias the identity.
template <class A>
using Param = A;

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
