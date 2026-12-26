template <class T, bool C>
struct Pick {
  using type = T;
};

constexpr bool f(unsigned long long) { return false; }

template <class V>
using Param = typename Pick<V, f(sizeof(V))>::type;

template <class... A>
void g1(Param<A>...) {}

template <class... A>
void g2(Param<A>...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
}
