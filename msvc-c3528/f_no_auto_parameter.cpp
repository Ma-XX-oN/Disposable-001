// f: as a, without the `auto P` template parameter: specialised on the type alone.
#include <type_traits>

template <class A>
constexpr bool indirect() { return std::is_class_v<A>; }

template <class A>
using Param = std::conditional_t<indirect<A>(), A&, A>;

template <class M>
struct Hook;

template <class C, class R, class... A>
struct Hook<R (C::*)(A...) const> {
  static inline R (Hook::*original)(Param<A>...) const = nullptr;
};

struct S {
  int get(int) const;
};

int main() { return Hook<decltype(&S::get)>::original == nullptr ? 0 : 1; }
