// u8: as u2, with two unrelated class templates of a pack and no specializations.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;


template <class... A>
struct H1 {
  static inline void (*p)(Param<A>...) = nullptr;
};

template <class... A>
struct H2 {
  static inline void (*p)(Param<A>...) = nullptr;
};

int main() {
  return H1<int>::p == nullptr && H2<int, int>::p == nullptr ? 0 : 1;
}
