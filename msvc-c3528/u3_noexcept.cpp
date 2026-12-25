// u3: as u, the specializations on function pointers with and without noexcept.
template <class T, bool B>
struct Pick {
  using type = T;
};

template <class A>
constexpr bool f() { return false; }

template <class A>
using Param = typename Pick<A, f<A>()>::type;

template <class M>
struct Hook;

template <class R, class... A>
struct Hook<R (*)(A...)> {
  static inline R (*original)(Param<A>...) = nullptr;
};

template <class R, class... A>
struct Hook<R (*)(A...) noexcept> {
  static inline R (*original)(Param<A>...) = nullptr;
};

int get(int) noexcept;
void set(int, int);

int main() {
  return Hook<decltype(&get)>::original == nullptr && Hook<decltype(&set)>::original == nullptr ? 0 : 1;
}
