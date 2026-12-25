template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

template <class... A>
struct H1 {
  void (*p)(Param<A>...);
};

template <class... A>
struct H2 {
  void (*p)(Param<A>...);
};

H2<int, int> y;
H1<int> x;
