// v3: as u8, with a non-static data member.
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
  void (*p)(Param<A>...) = nullptr;
};

template <class... A>
struct H2 {
  void (*p)(Param<A>...) = nullptr;
};

int main() {
  H1<int> x;
  H2<int, int> y;
  return x.p == nullptr && y.p == nullptr ? 0 : 1;
}
