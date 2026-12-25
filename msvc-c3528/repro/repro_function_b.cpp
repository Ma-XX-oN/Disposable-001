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

template <class... B>
void g2(Param<B>...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
}
