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

int main() {
  g1<int>(1);
  g1<int, int>(1, 2);
}
