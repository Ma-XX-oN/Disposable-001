// w: as v, but the two partial specializations belong to two different class templates.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

template <class... A>
struct L1;

template <class... A>
struct L2;

template <class T>
struct H1;

template <class T>
struct H2;

template <class... A>
struct H1<L1<A...>> {
  using type = void (*)(Param<A>...);
};

template <class... A>
struct H2<L2<A...>> {
  using type = void (*)(Param<A>...);
};

int main() {
  H1<L1<int>>::type x = nullptr;
  H2<L2<int, int>>::type y = nullptr;
  return x == nullptr && y == nullptr ? 0 : 1;
}
