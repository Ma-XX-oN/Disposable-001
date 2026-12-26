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

int main() {
  g1<int>(1);
  g1<int, int>(1, 2);
}
