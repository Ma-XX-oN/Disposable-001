// u2: as v, with a static data member instead of a member type.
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
  static inline void (*original)(Param<A>...) = nullptr;
};

template <class... A>
struct Hook<L2<A...>> {
  static inline void (*original)(Param<A>...) = nullptr;
};

int main() {
  return Hook<L1<int>>::original == nullptr && Hook<L2<int, int>>::original == nullptr ? 0 : 1;
}
