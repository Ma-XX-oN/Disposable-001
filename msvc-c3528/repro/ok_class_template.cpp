template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
struct ParamOf {
  using type = typename Pick<A, f<A>()>::type;
};

template <class... A>
void g1(typename ParamOf<A>::type...) {}

template <class... A>
void g2(typename ParamOf<A>::type...) {}

int main() {
  g1<int>(1);
  g2<int, int>(1, 2);
}
