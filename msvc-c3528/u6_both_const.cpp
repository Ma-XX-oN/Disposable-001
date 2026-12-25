// u6: as u, with both member functions const.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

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
  void set(int, int) const;
};

int main() {
  return Hook<decltype(&S::get)>::original == nullptr && Hook<decltype(&S::set)>::original == nullptr ? 0 : 1;
}
