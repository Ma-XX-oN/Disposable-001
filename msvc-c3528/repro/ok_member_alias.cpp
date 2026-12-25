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
  using type = void (*)(Param<A>...);
};

template <class... A>
struct H2 {
  using type = void (*)(Param<A>...);
};

H1<int>::type x = nullptr;
H2<int, int>::type y = nullptr;
