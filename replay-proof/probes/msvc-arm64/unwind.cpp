// Does MSVC's longjmp on arm64 unwind, running the destructors of the frames
// it leaves? Once as setjmp left the jump buffer, once with its Frame zeroed,
// as Replay's handler does on x64.
#include <setjmp.h>

#include <cstdio>

static jmp_buf env;

struct Noisy {
  ~Noisy() { std::puts("  a destructor ran"); }
};

static volatile bool never = false;

/** Jumps back to main. It could throw, so a caller with a destructor gets a cleanup an unwind would run. */
[[noreturn]] __declspec(noinline) void jump() {
  if (never) throw 1;
  longjmp(env, 1);
}

__declspec(noinline) void middle(bool zero) {
  Noisy n;
  if (zero) reinterpret_cast<_JUMP_BUFFER*>(&env)->Frame = 0;
  jump();
}

int main() {
  std::puts("Frame as setjmp left it:");
  if (setjmp(env) == 0) middle(false);
  std::puts("  back");
  std::puts("Frame zeroed:");
  if (setjmp(env) == 0) middle(true);
  std::puts("  back");
  return 0;
}
