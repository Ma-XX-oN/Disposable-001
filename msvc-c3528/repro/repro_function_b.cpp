template <class T, bool C>
struct Pick {
  using type = T;
};

template <class U>
constexpr bool f() { return false; }

template <class V>
using Param = typename Pick<V, f<V>()>::type;

template <class... A>
void g1(Param<A>...) {}

template <class... B>
void g2(Param<B>...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
}
