// u12: as u2, with a static member function instead of a static data member.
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

template <class M>
struct Hook;

template <class... A>
struct Hook<L1<A...>> {
  static void call(Param<A>...) {}
};

template <class... A>
struct Hook<L2<A...>> {
  static void call(Param<A>...) {}
};

int main() {
  Hook<L1<int>>::call(1);
  Hook<L2<int, int>>::call(1, 2);
  return 0;
}
