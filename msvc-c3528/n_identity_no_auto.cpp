// n: as m, without the `auto P` template parameter: specialised on the type alone.
template <class A>
using Param = A;

template <class M>
struct Hook;

template <class C, class R, class... A>
struct Hook<R (C::*)(A...)> {
  static inline R (*original)(Param<A>...) = nullptr;
};

template <class C, class R, class... A>
struct Hook<R (C::*)(A...) const> {
  static inline R (*original)(Param<A>...) = nullptr;
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() {
  return Hook<decltype(&S::get)>::original == nullptr && Hook<decltype(&S::set)>::original == nullptr ? 0 : 1;
}
