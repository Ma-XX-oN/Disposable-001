// Can RtlCaptureContext and RtlRestoreContext jump back as setjmp and longjmp
// do, without unwinding? On arm64 a longjmp unwinds, and with its jump
// buffer's Frame zeroed it crashes (unwind.cpp). The Noisy local in the frame
// the jump leaves must not be destroyed, and the program must go on after the
// capture.
#include <windows.h>

#include <cstdio>
#include <cstdlib>

struct Noisy {
  ~Noisy() { std::puts("  a destructor ran"); }
};

static CONTEXT ctx;
static volatile int jumped = 0;
static volatile bool never = false;

/** Jumps back to main. It could throw, so a caller with a destructor gets a cleanup an unwind would run. */
[[noreturn]] __declspec(noinline) void jump() {
  if (never) throw 1;
  jumped = 1;
  RtlRestoreContext(&ctx, nullptr);
  std::abort();  // not reached
}

__declspec(noinline) void middle() {
  Noisy n;
  jump();
}

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // nothing lost if it crashes
  std::puts("RtlCaptureContext, then RtlRestoreContext with no exception record:");
  RtlCaptureContext(&ctx);
  if (!jumped) middle();
  std::puts("  back");
  return 0;
}
