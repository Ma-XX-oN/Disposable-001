// o: as n, but the two partial specializations belong to two different class templates.
template <class A>
using Param = A;

template <class M>
struct H1;

template <class C, class R, class... A>
struct H1<R (C::*)(A...)> {
  static inline R (*original)(Param<A>...) = nullptr;
};

template <class M>
struct H2;

template <class C, class R, class... A>
struct H2<R (C::*)(A...) const> {
  static inline R (*original)(Param<A>...) = nullptr;
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() {
  return H2<decltype(&S::get)>::original == nullptr && H1<decltype(&S::set)>::original == nullptr ? 0 : 1;
}
