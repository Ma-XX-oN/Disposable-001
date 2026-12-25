// u10: as u2, the condition a call to a plain constexpr function.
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

template <class M>
struct Hook;

template <class... A>
struct Hook<L1<A...>> {
  static inline void (*p)(Param<A>...) = nullptr;
};

template <class... A>
struct Hook<L2<A...>> {
  static inline void (*p)(Param<A>...) = nullptr;
};

int main() {
  return Hook<L1<int>>::p == nullptr && Hook<L2<int, int>>::p == nullptr ? 0 : 1;
}
