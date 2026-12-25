// v: as u, the specializations on two class templates of a pack, with a member type.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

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
