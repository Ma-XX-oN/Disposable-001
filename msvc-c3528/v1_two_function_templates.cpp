// v1: as u8, with two function templates instead of two class templates.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

template <class... A>
void g1(Param<A>...) {}

template <class... A>
void g2(Param<A>...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
  return 0;
}
