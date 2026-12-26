template <class T, bool C>
struct Pick {
  using type = T;
};

template <class U>
constexpr bool f() { return false; }

template <class V>
struct ParamOf {
  using type = typename Pick<V, f<V>()>::type;
};

template <class... A>
void g1(typename ParamOf<A>::type...) {}

template <class... A>
void g2(typename ParamOf<A>::type...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
}
