// Does MSVC's longjmp on arm64 unwind, running the destructors of the frames
// it leaves? `unwind` leaves the jump buffer as setjmp left it; `unwind
// zeroed` zeroes its Frame first, as Replay's handler did on x64. Each runs
// in a process of its own, since an unwind can crash it. main's own object
// is destroyed before "back" only if the unwind goes past setjmp's frame
// (an exit unwind, RtlUnwindEx with no target frame).
#include <setjmp.h>

#include <cstdio>
#include <cstring>

static jmp_buf env;

struct Noisy {
  const char* who;
  ~Noisy() { std::printf("  %s destructor ran\n", who); }
};

static volatile bool never = false;

/** Jumps back to main. It could throw, so a caller with a destructor gets a cleanup an unwind would run. */
[[noreturn]] __declspec(noinline) void jump() {
  if (never) throw 1;
  longjmp(env, 1);
}

__declspec(noinline) void middle(bool zero) {
  Noisy n{"middle's"};
  if (zero) reinterpret_cast<_JUMP_BUFFER*>(&env)->Frame = 0;
  jump();
}

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // nothing lost if it crashes
  bool zero = argc > 1 && std::strcmp(argv[1], "zeroed") == 0;
  std::puts(zero ? "Frame zeroed:" : "Frame as setjmp left it:");
  Noisy outer{"main's"};
  if (setjmp(env) == 0) middle(zero);
  std::puts("  back");
  return 0;
}
