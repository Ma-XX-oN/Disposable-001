// t: r without the auto parameter, with plain function pointers.
template <bool B, class T, class F>
struct Cond {
  using type = T;
};
template <class T, class F>
struct Cond<false, T, F> {
  using type = F;
};

template <class A>
constexpr bool indirect() { return false; }

template <class A>
using Param = typename Cond<indirect<A>(), A&, A>::type;

template <class M>
struct Hook;

template <class C, class R, class... A>
struct Hook<R (C::*)(A...)> {
  static inline R (*original)(Param<A>...) = nullptr;
};

template <class C, class R, class... A>
struct Hook<R (C::*)(A...) const> {
  static inline R (*original)(Param<A>...) = nullptr;
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() {
  return Hook<decltype(&S::get)>::original == nullptr && Hook<decltype(&S::set)>::original == nullptr ? 0 : 1;
}
