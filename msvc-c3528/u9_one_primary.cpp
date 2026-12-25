// u9: as u8, with one class template instantiated for packs of two lengths.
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

int main() {
  return H1<int>::p == nullptr && H1<int, int>::p == nullptr ? 0 : 1;
}
