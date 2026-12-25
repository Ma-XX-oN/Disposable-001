// s: as r, the condition sizeof rather than a constexpr function.
template <bool B, class T, class F>
struct Cond {
  using type = T;
};
template <class T, class F>
struct Cond<false, T, F> {
  using type = F;
};

template <class A>
using Param = typename Cond<sizeof(A) == 0, A&, A>::type;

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
