template <class T, bool C>
struct Pick {
  using type = T;
};

template <class U>
constexpr bool f() { return false; }

template <class V>
using Param = typename Pick<V, f<V>()>::type;

template <class... A>
struct H1 {
  void (*p)(Param<A>...);
};

template <class... A>
struct H2 {
  void (*p)(Param<A>...);
};

H1<int> x;
H2<int, int> y;
