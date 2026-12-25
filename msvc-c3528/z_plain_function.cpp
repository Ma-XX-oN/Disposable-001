// z: as v, the condition a call to a plain constexpr function.
template <class T, bool B>
struct Pick {
  using type = T;
};

constexpr bool f(unsigned long long) { return false; }

template <class A>
using Param = typename Pick<A, f(sizeof(A))>::type;

template <class... A>
struct L1;

template <class... A>
struct L2;

template <class T>
struct Hook;

template <class... A>
struct Hook<L1<A...>> {
  using type = void (*)(Param<A>...);
};

template <class... A>
struct Hook<L2<A...>> {
  using type = void (*)(Param<A>...);
};

int main() {
  Hook<L1<int>>::type x = nullptr;
  Hook<L2<int, int>>::type y = nullptr;
  return x == nullptr && y == nullptr ? 0 : 1;
}
