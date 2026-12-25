// u4: as u3, with a member type instead of a static data member.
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
  using type = R (*)(Param<A>...);
};

template <class R, class... A>
struct Hook<R (*)(A...) noexcept> {
  using type = R (*)(Param<A>...);
};

int get(int) noexcept;
void set(int, int);

int main() {
  Hook<decltype(&get)>::type x = nullptr;
  Hook<decltype(&set)>::type y = nullptr;
  return x == nullptr && y == nullptr ? 0 : 1;
}
