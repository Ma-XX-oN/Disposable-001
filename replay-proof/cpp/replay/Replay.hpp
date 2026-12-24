// Replay's header: the not-implemented signal (REPLAY.md "C++ objects and
// constructors").  Code under test includes it only while some of its
// functions aren't written yet:
//
//   int Stack::pop() { replay_not_implemented(); }
//
// The signal is a plain call, not an exception, so it also works in noexcept
// functions and in builds with exceptions off.  Without a Replay harness it
// aborts; under Replay, the harness's handler jumps back to the hook or harness
// that called the function.

#pragma once

#include <cstdio>
#include <cstdlib>

#if defined(_MSC_VER)
#include <intrin.h>
#define REPLAY_NOINLINE __declspec(noinline)
#define REPLAY_RETURN_ADDRESS() _ReturnAddress()
#else
#define REPLAY_NOINLINE __attribute__((noinline))
#define REPLAY_RETURN_ADDRESS() __builtin_return_address(0)
#endif

/** Set by a Replay harness; `where` is an address inside the function that raised the signal. */
inline void (*replay_handler)(void* where) = nullptr;

/** The not-implemented signal: a function not yet written calls this. */
[[noreturn]] REPLAY_NOINLINE inline void replay_not_implemented() {
  void* where = REPLAY_RETURN_ADDRESS();
  if (replay_handler) replay_handler(where);
  std::fputs("replay_not_implemented: a function that isn't written yet was called\n", stderr);
  std::abort();
}
