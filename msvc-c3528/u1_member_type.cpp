// u1: as u, with a member type instead of a static data member.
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
  using type = R (*)(Param<A>...);
};

template <class C, class R, class... A>
struct Hook<R (C::*)(A...) const> {
  using type = R (*)(Param<A>...);
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() {
  Hook<decltype(&S::get)>::type x = nullptr;
  Hook<decltype(&S::set)>::type y = nullptr;
  return x == nullptr && y == nullptr ? 0 : 1;
}
