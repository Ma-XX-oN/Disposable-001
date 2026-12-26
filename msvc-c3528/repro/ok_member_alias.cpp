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
  using type = void (*)(Param<A>...);
};

template <class... A>
struct H2 {
  using type = void (*)(Param<A>...);
};

H1<int>::type x = nullptr;
H2<int, int>::type y = nullptr;
