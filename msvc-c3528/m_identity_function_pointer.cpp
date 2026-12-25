// m: as k, with plain function pointers instead of pointers to members.
template <class A>
using Param = A;

template <auto P, class M = decltype(P)>
struct Hook;

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...)> {
  static inline R (*original)(Param<A>...) = nullptr;
};

template <auto P, class C, class R, class... A>
struct Hook<P, R (C::*)(A...) const> {
  static inline R (*original)(Param<A>...) = nullptr;
};

struct S {
  int get(int) const;
  void set(int, int);
};

int main() { return Hook<&S::get>::original == nullptr && Hook<&S::set>::original == nullptr ? 0 : 1; }
