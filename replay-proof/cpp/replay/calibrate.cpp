// Replay's calibration program (REPLAY.md "C++ objects and constructors",
// Calibration): probes compiled with a view's own compiler and flags, which
// measure what Replay needs to know about the toolchain and C++ can't tell it.
// calibrate.py runs it once per probe group, each in a process of its own, so
// that a probe that crashes fails only its own group, and reads the facts each
// prints as JSON on stdout:
//
//   calibrate results   where a class a function returns by value arrives,
//                       each register found checked by writing through it
//   calibrate args      whether a by-value class argument comes by address,
//                       and whether the function called destroys it
//   calibrate align     whether a call within a file arrives with the ABI's
//                       stack alignment
//   calibrate jump <longjmp|restore> <plain|noexcept|hooked>
//                       whether the not-implemented signal's jump back to a
//                       setjmp returns to its mark without running a
//                       destructor of a frame it leaves: from a plain
//                       function, from a noexcept one, and from below a
//                       frida-gum hook that marks its place as Replay's hooks
//                       do; `restore` is Windows' RtlRestoreContext with a
//                       STATUS_LONGJUMP record
//
// Built for the surface view (without REPLAY_INTERCEPT), it has only the jump
// group, without `hooked`: that view hooks nothing.
//
// The probe classes have every key replay_abi.hpp distinguishes, at every
// size from 1 to 72 bytes and four larger ones, in variants that differ from
// each other only by what Replay can't see: a base class, members that are
// all floating point or all vectors, 8-byte alignment. calibrate.py takes a
// key and size as settled only where all its variants agree.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include <Replay.hpp>  // REPLAY_NOINLINE

#include "replay_abi.hpp"
#include "replay_jump.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#ifdef REPLAY_INTERCEPT
#include "frida-gum.h"
#include "replay_gum.hpp"
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#define REPLAY_PROBE_VECTOR __m128
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define REPLAY_PROBE_VECTOR float32x4_t
#endif
#endif

namespace {

using namespace replay;

int destroyed = 0;  // destructions of probe objects

// ---- the not-implemented signal's way back --------------------------------------

enum class Mechanism { Longjmp, Restore };
Mechanism mechanism = Mechanism::Longjmp;
SetjmpMark* mark = nullptr;

[[noreturn]] void jump_back() {
#if defined(_WIN32)
  if (mechanism == Mechanism::Restore) jump_restore(*mark);
#endif
  jump_longjmp(*mark);
}

struct Counted {
  ~Counted() { ++destroyed; }
};

/** Raises the signal from a frame with a destructor to run, as a skeleton can (a by-value argument's). */
REPLAY_NOINLINE int from_plain(int x) {
  Counted c;
  if (x >= 0) jump_back();
  return x;
}

/** The same from a noexcept function, which an unwinding jump can't leave. */
REPLAY_NOINLINE int from_noexcept(int x) noexcept {
  Counted c;
  if (x >= 0) jump_back();
  return x;
}

/** Calls f() below a place marked with setjmp: 1 when the jump came back to it, 0 when f returned. */
template <class F>
REPLAY_NOINLINE int below_mark(F f) {
  SetjmpMark m;
  mark = &m;
  if (REPLAY_MARK_SETJMP(m) == 0) {
    f();
    return 0;
  }
  return 1;
}

#ifdef REPLAY_INTERCEPT
int (*from_hooked_original)(int) = nullptr;

/** Hooked below: raises the signal from a frame with a destructor to run. */
REPLAY_NOINLINE int from_hooked(int x) {
  Counted c;
  if (x >= 0) jump_back();
  return x;
}

/** Replaces from_hooked as Replay's hooks do: saves frida-gum's state, marks its place, calls the original. */
int hooked_replacement(int x) {
  unsigned state = 0;
  gum_interceptor_save(&state);
  int came_back = below_mark([x] { from_hooked_original(x); });
  if (came_back) gum_interceptor_restore(&state);
  return came_back ? -1 : x;
}
#endif

int jump_group(const std::string& how, const std::string& probe) {
  if (how == "restore") {
#if defined(_WIN32)
    mechanism = Mechanism::Restore;
#else
    std::printf("{\"unavailable\": true}\n");
    return 0;
#endif
  } else if (how != "longjmp") {
    return 2;
  }
  destroyed = 0;
  bool came_back = false;
  if (probe == "plain") {
    came_back = below_mark([] { from_plain(1); }) == 1;
  } else if (probe == "noexcept") {
    came_back = below_mark([] { from_noexcept(1); }) == 1;
  } else if (probe == "hooked") {
#ifdef REPLAY_INTERCEPT
    gum_init_embedded();
    GumInterceptor* interceptor = gum_interceptor_obtain();
    gum_interceptor_begin_transaction(interceptor);
    GumReplaceReturn r = gum_interceptor_replace(interceptor, reinterpret_cast<void*>(&from_hooked),
                                                 reinterpret_cast<void*>(&hooked_replacement),
                                                 reinterpret_cast<gpointer*>(&from_hooked_original), nullptr);
    gum_interceptor_end_transaction(interceptor);
    if (r != GUM_REPLACE_OK) {
      std::printf("{\"replace_failed\": %d}\n", static_cast<int>(r));
      return 0;
    }
    int (*volatile call)(int) = &from_hooked;  // through the patched function
    came_back = call(1) == -1 && call(2) == -1;
    int during = destroyed;
    came_back = came_back && call(-3) == -3;  // and a call that returns still does, through the hook
    destroyed = during;  // not counting the destructor that return ran
#else
    return 2;
#endif
  } else {
    return 2;
  }
  std::printf("{\"came_back\": %s, \"destroyed\": %d}\n", came_back ? "true" : "false", destroyed);
  return 0;
}

}  // namespace

#ifdef REPLAY_INTERCEPT

// ---- stack alignment: the Shelf on Slots of the proof's stage 3e, where GCC ----
// called Slots::operator[](int) from Shelf::push, in the same file, with the
// stack 8 bytes off the ABI's alignment. External linkage, as there.

struct CalibrateSlots {
  int data_[8];
  int n_;
  int& operator[](int i);
  int operator[](int i) const;
};

int& CalibrateSlots::operator[](int i) { return data_[i]; }

int CalibrateSlots::operator[](int i) const { return data_[i]; }

struct CalibrateShelf {
  CalibrateSlots slots_;
  int n_;
  void push(int v);
  int peek() const;
};

void CalibrateShelf::push(int v) {
  slots_[n_] = v;
  ++n_;
}

int CalibrateShelf::peek() const {
  const CalibrateSlots& s = slots_;
  return s[n_ - 1];
}

namespace {

/** The code address in a function pointer, or in a pointer to a non-virtual member function (its first word). */
template <class F>
void* code_of(F f) {
  void* p;
  static_assert(sizeof(f) >= sizeof(p), "unexpected function pointer size");
  std::memcpy(&p, &f, sizeof p);
  return p;
}

/** Whether a call arrived with the ABI's stack alignment: 16 bytes before the call pushed its return address on x86-64. */
bool aligned(guint64 sp) {
#if defined(__x86_64__) || defined(_M_X64)
  return (sp + 8) % 16 == 0;
#else
  return sp % 16 == 0;
#endif
}

// ---- the probe classes ---------------------------------------------------------

struct Empty {};

template <std::size_t N>
struct Chars {
  unsigned char b[N];
};
template <std::size_t N>
struct Based : Empty {
  unsigned char b[N];
};
template <std::size_t N>
struct Longs {
  long long v[N / 8];
};
template <class F, int C>
struct Floating {
  F f[C];
};
template <std::size_t N>
struct Ctor {
  Ctor() { std::memset(b, 0, N); }
  unsigned char b[N];
};
template <std::size_t N>
class Private {
  unsigned char b[N];

 public:
  unsigned char first() const { return b[0]; }
};
// The kinds trivial for calls whose members can all be floating point, which
// an ABI may then return in floating-point registers (AArch64's composite
// types), as their floating-point variants: with a user constructor, private
// members, or a copy assignment of its own.
template <class F, int C>
struct CtorFloating {
  CtorFloating() {
    for (F& x : f) x = F{};
  }
  F f[C];
};
template <class F, int C>
class PrivateFloating {
  F f[C];

 public:
  F first() const { return f[0]; }
};
template <class F, int C>
struct AssignFloating {
  F f[C];
  AssignFloating& operator=(const AssignFloating& o) {
    for (int k = 0; k < C; ++k) f[k] = o.f[k];
    return *this;
  }
};
template <class F, int C>
struct CtorAssignFloating {
  CtorAssignFloating() {
    for (F& x : f) x = F{};
  }
  CtorAssignFloating& operator=(const CtorAssignFloating& o) {
    for (int k = 0; k < C; ++k) f[k] = o.f[k];
    return *this;
  }
  F f[C];
};

template <std::size_t N>
struct Assign {
  unsigned char b[N];
  Assign& operator=(const Assign& o) {
    std::memcpy(b, o.b, N);
    return *this;
  }
};
template <std::size_t N>
struct CtorAssign {
  CtorAssign() { std::memset(b, 0, N); }
  CtorAssign& operator=(const CtorAssign& o) {
    std::memcpy(b, o.b, N);
    return *this;
  }
  unsigned char b[N];
};
template <std::size_t N>
struct Copy {
  Copy() { std::memset(b, 0, N); }
  Copy(const Copy& o) { std::memcpy(b, o.b, N); }
  unsigned char b[N];
};
template <std::size_t N>
struct Dtor {
  unsigned char b[N];
  ~Dtor() { ++destroyed; }
};
template <std::size_t N>
struct BasedDtor : Empty {
  unsigned char b[N];
  ~BasedDtor() { ++destroyed; }
};
template <std::size_t N>
struct DtorAssign {
  unsigned char b[N];
  DtorAssign& operator=(const DtorAssign& o) {
    std::memcpy(b, o.b, N);
    return *this;
  }
  ~DtorAssign() { ++destroyed; }
};
template <std::size_t N>
struct CtorDtor {
  CtorDtor() { std::memset(b, 0, N); }
  ~CtorDtor() { ++destroyed; }
  unsigned char b[N];
};
template <std::size_t N>
struct CtorDtorAssign {
  CtorDtorAssign() { std::memset(b, 0, N); }
  CtorDtorAssign& operator=(const CtorDtorAssign& o) {
    std::memcpy(b, o.b, N);
    return *this;
  }
  ~CtorDtorAssign() { ++destroyed; }
  unsigned char b[N];
};
// The kinds whose copy and move constructors are trivial but whose destructor
// isn't, which an ABI may pass by value in registers (MSVC: in integer
// registers, as their bytes), as floating-point variants for the argument
// probes: an ABI could pass one whose members are all floating point in
// floating-point registers instead.
template <class F, int C>
struct DtorFloating {
  F f[C];
  ~DtorFloating() { ++destroyed; }
};
template <class F, int C>
struct DtorAssignFloating {
  F f[C];
  DtorAssignFloating& operator=(const DtorAssignFloating& o) {
    for (int k = 0; k < C; ++k) f[k] = o.f[k];
    return *this;
  }
  ~DtorAssignFloating() { ++destroyed; }
};
template <class F, int C>
struct CtorDtorFloating {
  CtorDtorFloating() {
    for (F& x : f) x = F{};
  }
  ~CtorDtorFloating() { ++destroyed; }
  F f[C];
};
template <class F, int C>
struct CtorDtorAssignFloating {
  CtorDtorAssignFloating() {
    for (F& x : f) x = F{};
  }
  CtorDtorAssignFloating& operator=(const CtorDtorAssignFloating& o) {
    for (int k = 0; k < C; ++k) f[k] = o.f[k];
    return *this;
  }
  ~CtorDtorAssignFloating() { ++destroyed; }
  F f[C];
};
template <std::size_t N>
struct CopyDtor {
  CopyDtor() { std::memset(b, 0, N); }
  CopyDtor(const CopyDtor& o) { std::memcpy(b, o.b, N); }
  ~CopyDtor() { ++destroyed; }
  unsigned char b[N];
};
template <std::size_t N>
struct BasedCopyDtor : Empty {
  BasedCopyDtor() { std::memset(b, 0, N); }
  BasedCopyDtor(const BasedCopyDtor& o) { std::memcpy(b, o.b, N); }
  ~BasedCopyDtor() { ++destroyed; }
  unsigned char b[N];
};
template <std::size_t N>
struct Move {
  Move() { std::memset(b, 0, N); }
  Move(Move&& o) noexcept { std::memcpy(b, o.b, N); }
  unsigned char b[N];
};
template <std::size_t N>
struct MoveDtor {
  MoveDtor() { std::memset(b, 0, N); }
  MoveDtor(MoveDtor&& o) noexcept { std::memcpy(b, o.b, N); }
  ~MoveDtor() { ++destroyed; }
  unsigned char b[N];
};

// Members, of one byte, whose special members make an aggregate holding one
// lose a trait: as a class holding a std::string or std::unique_ptr does.
struct CopyMember {
  unsigned char c;
  CopyMember() : c(0) {}
  CopyMember(const CopyMember& o) : c(o.c) {}
  CopyMember& operator=(const CopyMember&) = default;
};
struct MoveMember {
  unsigned char c;
  MoveMember() : c(0) {}
  MoveMember(MoveMember&& o) noexcept : c(o.c) {}
  MoveMember& operator=(MoveMember&& o) noexcept {
    c = o.c;
    return *this;
  }
};
struct CopyDtorMember {
  unsigned char c;
  CopyDtorMember() : c(0) {}
  CopyDtorMember(const CopyDtorMember& o) : c(o.c) {}
  CopyDtorMember& operator=(const CopyDtorMember&) = default;
  ~CopyDtorMember() { ++destroyed; }
};
struct MoveDtorMember {
  unsigned char c;
  MoveDtorMember() : c(0) {}
  MoveDtorMember(MoveDtorMember&& o) noexcept : c(o.c) {}
  MoveDtorMember& operator=(MoveDtorMember&& o) noexcept {
    c = o.c;
    return *this;
  }
  ~MoveDtorMember() { ++destroyed; }
};

/** An aggregate of N bytes holding an M. */
template <class M, std::size_t N, bool More = (N > 1)>
struct Has {
  M m;
  unsigned char b[N - 1];
};
template <class M, std::size_t N>
struct Has<M, N, false> {
  M m;
};
template <std::size_t N>
using HasCopy = Has<CopyMember, N>;
template <std::size_t N>
using HasMove = Has<MoveMember, N>;
template <std::size_t N>
using HasCopyDtor = Has<CopyDtorMember, N>;
template <std::size_t N>
using HasMoveDtor = Has<MoveDtorMember, N>;

// Each kind's key, checked on every compiler, so that the probes measure the keys meant.
using namespace replay::abi;
constexpr int kAll = kAggregate | kTriviallyCopyable | kTrivialCtors | kTriviallyDestructible | kTriviallyCopyAssignable;
static_assert(key_v<Chars<8>> == kAll && key_v<Based<8>> == kAll && key_v<Longs<8>> == kAll &&
                  key_v<Floating<double, 2>> == kAll,
              "plain aggregates");
static_assert(key_v<Ctor<8>> == (kAll & ~kAggregate) && key_v<Private<8>> == (kAll & ~kAggregate), "trivially copyable");
static_assert(key_v<Assign<8>> == (kAggregate | kTrivialCtors | kTriviallyDestructible), "Assign");
static_assert(key_v<CtorAssign<8>> == (kTrivialCtors | kTriviallyDestructible), "CtorAssign");
static_assert(key_v<Copy<8>> == (kTriviallyDestructible | kTriviallyCopyAssignable), "Copy");
static_assert(key_v<Dtor<8>> == (kAggregate | kTrivialCtors | kTriviallyCopyAssignable) &&
                  key_v<BasedDtor<8>> == key_v<Dtor<8>>,
              "Dtor");
static_assert(key_v<DtorAssign<8>> == (kAggregate | kTrivialCtors), "DtorAssign");
static_assert(key_v<CtorDtor<8>> == (kTrivialCtors | kTriviallyCopyAssignable), "CtorDtor");
static_assert(key_v<CtorDtorAssign<8>> == kTrivialCtors, "CtorDtorAssign");
static_assert(key_v<CopyDtor<8>> == kTriviallyCopyAssignable && key_v<BasedCopyDtor<8>> == key_v<CopyDtor<8>>,
              "CopyDtor");
static_assert(key_v<Move<8>> == kTriviallyDestructible, "Move");
static_assert(key_v<MoveDtor<8>> == 0, "MoveDtor");
static_assert(key_v<HasCopy<8>> == (kAggregate | kTriviallyDestructible | kTriviallyCopyAssignable), "HasCopy");
static_assert(key_v<HasMove<8>> == (kAggregate | kTriviallyDestructible), "HasMove");
static_assert(key_v<HasCopyDtor<8>> == (kAggregate | kTriviallyCopyAssignable), "HasCopyDtor");
static_assert(key_v<HasMoveDtor<8>> == kAggregate, "HasMoveDtor");
static_assert(key_v<CtorFloating<double, 2>> == key_v<Ctor<16>> && key_v<PrivateFloating<double, 2>> == key_v<Ctor<16>> &&
                  key_v<AssignFloating<double, 2>> == key_v<Assign<16>> &&
                  key_v<CtorAssignFloating<double, 2>> == key_v<CtorAssign<16>>,
              "the floating-point variants have their kinds' keys");
static_assert(key_v<DtorFloating<double, 2>> == key_v<Dtor<16>> &&
                  key_v<DtorAssignFloating<double, 2>> == key_v<DtorAssign<16>> &&
                  key_v<CtorDtorFloating<double, 2>> == key_v<CtorDtor<16>> &&
                  key_v<CtorDtorAssignFloating<double, 2>> == key_v<CtorDtorAssign<16>>,
              "the argument probes' floating-point variants have their kinds' keys");

// ---- where a by-value result arrives -------------------------------------------

// Each probe takes eight integer arguments, which the calls pass as 1 to 8, so
// that every argument register holds a known value rather than whatever the
// caller left there, and only the hidden pointer, if there is one, can hold
// the local's address. Without them, GCC 14 on macOS left a free function's
// results of one kind unsettled, as when a second register holds that address.
#define REPLAY_PROBE_PARAMS long long, long long, long long, long long, long long, long long, long long, long long
#define REPLAY_PROBE_ARGS 1, 2, 3, 4, 5, 6, 7, 8

template <class P>
P free_result(REPLAY_PROBE_PARAMS) {
  return P{};
}

struct Host {
  int tag = 0;
  template <class P>
  P member_result(REPLAY_PROBE_PARAMS) {
    (void)tag;
    return P{};
  }
  template <class P>
  static P static_result(REPLAY_PROBE_PARAMS) {
    return P{};
  }
};
Host host;

// Each call builds the result into a local, `P local = f();`, and reports the
// local's address afterwards: what Replay binds a name to is the caller's own
// object, so a register counts only when it holds that address. Nothing else
// is called first: a placement new before the call (`new (into) P(f())`) left
// `into` in rdx with MSVC, as if it were the pointer. Each also reports the
// local's first byte, for the check that writes through the register found.
int local_first = -1;

template <class P>
REPLAY_NOINLINE void call_free(const void** local_at) {
  P local = free_result<P>(REPLAY_PROBE_ARGS);
  *local_at = &local;
  local_first = reinterpret_cast<const unsigned char*>(&local)[0];
}
template <class P>
REPLAY_NOINLINE void call_member(const void** local_at) {
  P local = host.member_result<P>(REPLAY_PROBE_ARGS);
  *local_at = &local;
  local_first = reinterpret_cast<const unsigned char*>(&local)[0];
}
template <class P>
REPLAY_NOINLINE void call_static(const void** local_at) {
  P local = Host::static_result<P>(REPLAY_PROBE_ARGS);
  *local_at = &local;
  local_first = reinterpret_cast<const unsigned char*>(&local)[0];
}

/** Makes a probe's call from a deeper frame, so that its local is somewhere else. */
REPLAY_NOINLINE void call_deeper(void (*call)(const void**), const void** local_at) {
  volatile unsigned char pad[200];
  pad[0] = 0;
  call(local_at);
  (void)pad[0];
}

/** The registers each probe call arrived with: the two that measure, and the third that checks by writing through. */
constexpr int kProbeCalls = 3;

struct ResultProbe {
  const char* fn;  ///< "member", "free" or "static"
  int key;
  std::size_t size;
  const char* variant;
  void* code;
  void (*call)(const void** local_at);
  guint64 regs[kProbeCalls][abi::kRegisterCount];
  bool seen[kProbeCalls];
};
std::vector<ResultProbe> result_probes;

template <class P>
void add_result(const char* variant, bool with_static) {
  result_probes.push_back({"free", key_v<P>, sizeof(P), variant, code_of(&free_result<P>), &call_free<P>, {}, {}});
  result_probes.push_back(
      {"member", key_v<P>, sizeof(P), variant, code_of(&Host::member_result<P>), &call_member<P>, {}, {}});
  if (with_static)
    result_probes.push_back(
        {"static", key_v<P>, sizeof(P), variant, code_of(&Host::static_result<P>), &call_static<P>, {}, {}});
}

template <template <std::size_t> class K, std::size_t... I>
void add_results(const char* variant, bool with_static, std::index_sequence<I...>) {
  (add_result<K<I + 1>>(variant, with_static), ...);
  add_result<K<80>>(variant, with_static);
  add_result<K<96>>(variant, with_static);
  add_result<K<128>>(variant, with_static);
  add_result<K<256>>(variant, with_static);
}

template <template <class, int> class K, class F>
void add_floating_kind(const char* variant, bool with_static) {
  add_result<K<F, 1>>(variant, with_static);
  add_result<K<F, 2>>(variant, with_static);
  add_result<K<F, 3>>(variant, with_static);
  add_result<K<F, 4>>(variant, with_static);
}

/** One to four members of type F: in a plain aggregate, and in each other kind trivial for calls. */
template <class F>
void add_floating(const char* variant) {
  add_floating_kind<Floating, F>(variant, true);
  add_floating_kind<CtorFloating, F>(variant, true);
  add_floating_kind<PrivateFloating, F>(variant, true);
  add_floating_kind<AssignFloating, F>(variant, false);
  add_floating_kind<CtorAssignFloating, F>(variant, false);
}

template <std::size_t... I>
void add_longs(std::index_sequence<I...>) {
  (add_result<Longs<8 * (I + 1)>>("8-aligned", true), ...);
}

void add_all_results() {
  using Sizes = std::make_index_sequence<72>;
  add_results<Chars>("plain", true, Sizes{});
  add_results<Based>("with a base", true, Sizes{});
  add_results<Ctor>("user constructor", true, Sizes{});
  add_results<Private>("private member", true, Sizes{});
  add_results<Assign>("plain", false, Sizes{});
  add_results<CtorAssign>("plain", false, Sizes{});
  add_results<Copy>("plain", false, Sizes{});
  add_results<Dtor>("plain", false, Sizes{});
  add_results<BasedDtor>("with a base", false, Sizes{});
  add_results<DtorAssign>("plain", false, Sizes{});
  add_results<CtorDtor>("plain", false, Sizes{});
  add_results<CtorDtorAssign>("plain", false, Sizes{});
  add_results<CopyDtor>("plain", false, Sizes{});
  add_results<BasedCopyDtor>("with a base", false, Sizes{});
  add_results<Move>("plain", false, Sizes{});
  add_results<MoveDtor>("plain", false, Sizes{});
  add_results<HasCopy>("member", false, Sizes{});
  add_results<HasMove>("member", false, Sizes{});
  add_results<HasCopyDtor>("member", false, Sizes{});
  add_results<HasMoveDtor>("member", false, Sizes{});
  add_floating<float>("all float");
  add_floating<double>("all double");
  add_floating<long double>("all long double");
#ifdef REPLAY_PROBE_VECTOR
  add_floating<REPLAY_PROBE_VECTOR>("all vector");
#endif
  add_longs(std::make_index_sequence<9>{});
  add_result<Longs<80>>("8-aligned", true);
  add_result<Longs<96>>("8-aligned", true);
  add_result<Longs<128>>("8-aligned", true);
  add_result<Longs<256>>("8-aligned", true);
}

ResultProbe* current_result = nullptr;
int current_call = 0;
int verify_register = -1;  // the third call's: the register a marker is written through as the probe returns

/** A byte no probe class starts with: every one starts zeroed. */
constexpr unsigned char kMarker = 0xA5;

void on_result_enter(GumInvocationContext* ic, gpointer) {
  ResultProbe* p = current_result;
  if (!p || p->seen[current_call]) return;
  for (int k = 0; k < abi::kRegisterCount; ++k) p->regs[current_call][k] = register_value(ic->cpu_context, k);
  p->seen[current_call] = true;
}

/**
 * The check of a register found: as the probe returns, before its caller
 * does anything with the result, a marker goes through the pointer the
 * register came in with. If that was the pointer to the caller's object, the
 * object now holds the marker; if the register only held the object's address
 * by chance, the caller then copies the result over it, marker and all.
 */
void on_result_leave(GumInvocationContext*, gpointer) {
  ResultProbe* p = current_result;
  if (!p || current_call != 2 || verify_register < 0 || !p->seen[2]) return;
  *reinterpret_cast<unsigned char*>(static_cast<std::uintptr_t>(p->regs[2][verify_register])) = kMarker;
}

/**
 * Proof only: REPLAY_CALIBRATION_FAKE_PROBE="<member|free> <key> <size>=<register>"
 * makes the probes of that function kind, key and size claim the register,
 * whatever they found, so that the check by writing through it is seen to
 * refuse a wrong one. Its register must hold a writable address, such as
 * `this`.
 */
struct FakeProbe {
  std::string fn;
  int key = -1;
  std::size_t size = 0;
  int reg = -1;
};

FakeProbe fake_probe() {
  FakeProbe f;
  const char* text = std::getenv("REPLAY_CALIBRATION_FAKE_PROBE");
  if (!text) return f;
  char fn[16] = {}, reg[16] = {};
  unsigned long long size = 0;
  if (std::sscanf(text, "%15s %d %llu=%15s", fn, &f.key, &size, reg) != 4) return f;
  f.fn = fn;
  f.size = static_cast<std::size_t>(size);
  for (int r = 0; r < abi::kRegisterCount; ++r)
    if (std::strcmp(abi::kRegisterNames[r], reg) == 0) f.reg = r;
  return f;
}

// ---- how a by-value argument comes, and who destroys it --------------------------

const void* param_seen = nullptr;

template <class P>
REPLAY_NOINLINE void take(P p) {
  param_seen = &p;
}

/** A byte each probe argument is filled with, so that its bytes can be told in a register. */
constexpr unsigned char kArgPattern = 0x5A;

template <class P>
void call_take() {
  P p{};
  std::memset(static_cast<void*>(&p), kArgPattern, sizeof p);
  take<P>(std::move(p));
}

/**
 * How an argument came: "address" when the first argument register holds the
 * address of the parameter the function sees; "in place" when it holds the
 * argument's own bytes; "elsewhere" otherwise, as in floating-point registers.
 */
std::string arg_came(guint64 arg0, std::size_t size) {
  if (arg0 == reinterpret_cast<guint64>(param_seen)) return "address";
  for (std::size_t k = 0; k < size && k < 8; ++k)
    if (((arg0 >> (8 * k)) & 0xFF) != kArgPattern) return "elsewhere";
  return "in place";
}

/** 1 when the function called destroys its by-value argument, before the call's full expression ends. */
template <class P>
int destroyed_by_take() {
  int before = destroyed, during = 0;
  (take<P>(P{}), during = destroyed);
  return during - before;
}

struct ArgProbe {
  int key;
  std::size_t size;
  const char* variant;
  void* code;
  void (*call)();
  int (*destroyed_by)();  ///< null for a class whose destructor is trivial
  guint64 arg0;
  bool seen;
};
std::vector<ArgProbe> arg_probes;

template <class P>
void add_arg(const char* variant) {
  int (*by)() = std::is_trivially_destructible_v<P> ? nullptr : &destroyed_by_take<P>;
  arg_probes.push_back({key_v<P>, sizeof(P), variant, code_of(&take<P>), &call_take<P>, by, 0, false});
}

template <template <std::size_t> class K, std::size_t... I>
void add_args(const char* variant, std::index_sequence<I...>) {
  (add_arg<K<I + 1>>(variant), ...);
  add_arg<K<80>>(variant);
  add_arg<K<96>>(variant);
  add_arg<K<128>>(variant);
  add_arg<K<256>>(variant);
}

template <template <class, int> class K, class F>
void add_floating_arg_kind(const char* variant) {
  add_arg<K<F, 1>>(variant);
  add_arg<K<F, 2>>(variant);
  add_arg<K<F, 3>>(variant);
  add_arg<K<F, 4>>(variant);
}

/** One to four members of type F, in each kind whose copy is trivial but whose destruction isn't. */
template <class F>
void add_floating_args(const char* variant) {
  add_floating_arg_kind<DtorFloating, F>(variant);
  add_floating_arg_kind<DtorAssignFloating, F>(variant);
  add_floating_arg_kind<CtorDtorFloating, F>(variant);
  add_floating_arg_kind<CtorDtorAssignFloating, F>(variant);
}

/** Only classes whose copy or destruction isn't trivial: a hook takes any other one as it's declared. */
void add_all_args() {
  using Sizes = std::make_index_sequence<72>;
  add_args<Copy>("plain", Sizes{});
  add_args<Dtor>("plain", Sizes{});
  add_args<BasedDtor>("with a base", Sizes{});
  add_args<DtorAssign>("plain", Sizes{});
  add_args<CtorDtor>("plain", Sizes{});
  add_args<CtorDtorAssign>("plain", Sizes{});
  add_args<CopyDtor>("plain", Sizes{});
  add_args<BasedCopyDtor>("with a base", Sizes{});
  add_args<Move>("plain", Sizes{});
  add_args<MoveDtor>("plain", Sizes{});
  add_args<HasCopy>("member", Sizes{});
  add_args<HasMove>("member", Sizes{});
  add_args<HasCopyDtor>("member", Sizes{});
  add_args<HasMoveDtor>("member", Sizes{});
  add_floating_args<float>("all float");
  add_floating_args<double>("all double");
  add_floating_args<long double>("all long double");
#ifdef REPLAY_PROBE_VECTOR
  add_floating_args<REPLAY_PROBE_VECTOR>("all vector");
#endif
}

ArgProbe* current_arg = nullptr;

void on_arg_enter(GumInvocationContext* ic, gpointer) {
  ArgProbe* p = current_arg;
  if (!p || p->seen) return;
  p->arg0 = first_arg(ic->cpu_context);
  p->seen = true;
}

// ---- running a group -------------------------------------------------------------

GumInterceptor* start() {
#if defined(_WIN32)
  LoadLibraryW(L"dbghelp.dll");  // frida-gum loads its own folder's copy otherwise (intercept.cpp)
#endif
  gum_init_embedded();
  return gum_interceptor_obtain();
}

/** Attaches `on_enter`, and `on_leave` if given, to each code address; returns how many attachments failed. */
template <class Probe>
int attach_all(GumInterceptor* interceptor, std::vector<Probe>& probes, GumInvocationCallback on_enter,
               std::vector<bool>& attached, GumInvocationCallback on_leave = nullptr) {
  GumInvocationListener* listener = gum_make_call_listener(on_enter, on_leave, nullptr, nullptr);
  attached.assign(probes.size(), false);
  int failed = 0;
  gum_interceptor_begin_transaction(interceptor);
  for (std::size_t k = 0; k < probes.size(); ++k) {
    attached[k] = gum_interceptor_attach(interceptor, probes[k].code, listener, nullptr) == GUM_ATTACH_OK;
    failed += !attached[k];
  }
  gum_interceptor_end_transaction(interceptor);
  return failed;
}

int results_group() {
  GumInterceptor* interceptor = start();
  add_all_results();
  FakeProbe faked = fake_probe();
  std::vector<bool> attached;
  attach_all(interceptor, result_probes, on_result_enter, attached, on_result_leave);
  std::printf("{\"registers\": [");
  for (int r = 0; r < abi::kRegisterCount; ++r) std::printf("%s\"%s\"", r ? ", " : "", abi::kRegisterNames[r]);
  std::printf("],\n \"probes\": [\n");
  for (std::size_t k = 0; k < result_probes.size(); ++k) {
    ResultProbe& p = result_probes[k];
    std::string where;
    const char* verified = "null";  // no register to check
    if (!attached[k]) {
      where = "not attached";
    } else {
      const void* local_at[2] = {nullptr, nullptr};
      current_result = &p;
      current_call = 0;
      p.call(&local_at[0]);
      current_call = 1;
      call_deeper(p.call, &local_at[1]);
      current_result = nullptr;
      if (!p.seen[0] || !p.seen[1]) {
        where = "not seen";
      } else if (local_at[0] == local_at[1]) {
        where = "not moved";  // the deeper call's local wasn't elsewhere
      } else {
        std::string found;
        int matches = 0, claimed = -1;
        for (int r = 0; r < abi::kRegisterCount; ++r)
          if (p.regs[0][r] == reinterpret_cast<guint64>(local_at[0]) &&
              p.regs[1][r] == reinterpret_cast<guint64>(local_at[1])) {
            found += (matches++ ? "," : "") + std::string(abi::kRegisterNames[r]);
            claimed = r;
          }
        // No pointer: in registers, or a temporary the caller then copies
        // (MSVC at /Od, for a trivially copyable class, and for an aggregate
        // holding a member whose copy constructor isn't trivial).
        where = matches == 0 ? "no pointer" : matches == 1 ? found : "ambiguous:" + found;
        if (matches != 1) claimed = -1;
        if (faked.reg >= 0 && faked.fn == p.fn && faked.key == p.key && faked.size == p.size) {
          claimed = faked.reg;
          where = abi::kRegisterNames[faked.reg];
        }
        if (claimed >= 0) {  // the check: a third call, a marker written through the register as it returns
          const void* local_at_third = nullptr;
          local_first = -1;
          verify_register = claimed;
          current_result = &p;
          current_call = 2;
          p.call(&local_at_third);
          current_result = nullptr;
          verify_register = -1;
          verified = p.seen[2] && local_first == kMarker ? "true" : "false";
        }
      }
    }
    std::printf("  [\"%s\", %d, %zu, \"%s\", \"%s\", %s]%s\n", p.fn, p.key, p.size, p.variant, where.c_str(), verified,
                k + 1 < result_probes.size() ? "," : "");
  }
  std::printf("]}\n");
  return 0;
}

int args_group() {
  GumInterceptor* interceptor = start();
  add_all_args();
  std::vector<bool> attached;
  attach_all(interceptor, arg_probes, on_arg_enter, attached);
  std::printf("{\"probes\": [\n");
  for (std::size_t k = 0; k < arg_probes.size(); ++k) {
    ArgProbe& p = arg_probes[k];
    std::string how;
    if (!attached[k]) {
      how = "not attached";
    } else {
      current_arg = &p;
      param_seen = nullptr;
      p.call();
      current_arg = nullptr;
      how = !p.seen ? "not seen" : arg_came(p.arg0, p.size);
    }
    int by_callee = p.destroyed_by ? p.destroyed_by() : -1;  // -1: its destructor is trivial
    std::printf("  [%d, %zu, \"%s\", \"%s\", %d]%s\n", p.key, p.size, p.variant, how.c_str(), by_callee,
                k + 1 < arg_probes.size() ? "," : "");
  }
  std::printf("]}\n");
  return 0;
}

guint64 align_sp = 0;
bool align_seen = false;

void on_align_enter(GumInvocationContext* ic, gpointer) {
  align_sp = sp_of(ic->cpu_context);
  align_seen = true;
}

int align_group() {
  GumInterceptor* interceptor = start();
  struct Probe {
    const char* name;
    void* code;
    void (*call)();
  };
  std::vector<Probe> probes = {
      {"Slots::operator[](int) from Shelf::push(int)",
       code_of(static_cast<int& (CalibrateSlots::*)(int)>(&CalibrateSlots::operator[])),
       [] {
         CalibrateShelf s{};
         s.push(4);
       }},
      {"Slots::operator[](int) const from Shelf::peek() const",
       code_of(static_cast<int (CalibrateSlots::*)(int) const>(&CalibrateSlots::operator[])),
       [] {
         CalibrateShelf s{};
         s.n_ = 1;
         (void)s.peek();
       }},
  };
  std::vector<bool> attached;
  attach_all(interceptor, probes, on_align_enter, attached);
  std::printf("{\"probes\": [\n");
  for (std::size_t k = 0; k < probes.size(); ++k) {
    align_seen = false;
    probes[k].call();
    std::string how = !attached[k] ? "\"not attached\"" : !align_seen ? "\"not seen\"" : aligned(align_sp) ? "true" : "false";
    std::printf("  [\"%s\", %s, %llu]%s\n", probes[k].name, how.c_str(),
                static_cast<unsigned long long>(align_sp % 16), k + 1 < probes.size() ? "," : "");
  }
  std::printf("]}\n");
  return 0;
}

}  // namespace

#endif  // REPLAY_INTERCEPT

int main(int argc, char** argv) {
  std::string group = argc > 1 ? argv[1] : "";
  if (group == "jump" && argc > 3) return jump_group(argv[2], argv[3]);
#ifdef REPLAY_INTERCEPT
  if (group == "results") return results_group();
  if (group == "args") return args_group();
  if (group == "align") return align_group();
#endif
  std::fprintf(stderr, "usage: calibrate results|args|align|jump <longjmp|restore> <plain|noexcept|hooked>\n");
  return 2;
}
