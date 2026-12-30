// Can setjmp mark the place and RtlRestoreContext jump back to it, given a
// STATUS_LONGJUMP exception record pointing at the jump buffer? Microsoft's
// page for RtlRestoreContext says it then "will copy the non-volatile state
// from the jump buffer in to the context record before the context record is
// restored". Nothing is unwound, so the Noisy local in the frame the jump
// leaves must not be destroyed.
//
// `record os` sets only the return register (volatile, so no jump buffer has
// it) and leaves the program counter and stack pointer to the record: if the
// program goes on after the capture instead, they aren't copied (exit 3).
// `record set` also sets them from the jump buffer. Either way main prints
// the values setjmp's caller kept, unchanged since setjmp, which an optimised
// build holds in non-volatile registers.
#include <windows.h>
#include <setjmp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))  // MinGW GCC and Clang
#endif

struct Noisy {
  ~Noisy() { std::puts("  a destructor ran"); }
};

static jmp_buf env;
static CONTEXT ctx;
static volatile bool restoring = false;
static volatile bool never = false;

/** Jumps back to main. It could throw, so a caller with a destructor gets a cleanup an unwind would run. */
[[noreturn]] NOINLINE void jump(bool set) {
  if (never) throw 1;
  RtlCaptureContext(&ctx);
  if (restoring) {
    std::puts("  the program counter wasn't taken from the jump buffer");
    std::exit(3);
  }
  auto* jb = reinterpret_cast<_JUMP_BUFFER*>(&env);
#if defined(_M_X64) || defined(__x86_64__)
  ctx.Rax = 1;
  if (set) {
    ctx.Rip = jb->Rip;
    ctx.Rsp = jb->Rsp;
  }
#elif defined(_M_ARM64) || defined(__aarch64__)
  ctx.X0 = 1;
  if (set) {
    ctx.Pc = jb->Lr;
    ctx.Sp = jb->Sp;
  }
#endif
  EXCEPTION_RECORD rec = {};
  rec.ExceptionCode = STATUS_LONGJUMP;
  rec.NumberParameters = 1;
  rec.ExceptionInformation[0] = reinterpret_cast<ULONG_PTR>(jb);
  restoring = true;
  RtlRestoreContext(&ctx, &rec);
  std::abort();  // not reached
}

NOINLINE void middle(bool set) {
  Noisy n;
  jump(set);
}

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // nothing lost if it crashes
  bool set = argc > 1 && std::strcmp(argv[1], "set") == 0;
  std::printf("setjmp, then RtlRestoreContext with a STATUS_LONGJUMP record, %s:\n",
              set ? "program counter and stack pointer set from the jump buffer" : "the rest left to the record");
  long long a = argc * 1234567LL;  // unchanged after setjmp, so the C standard keeps their values
  double d = argc * 2.5;
  int r = setjmp(env);
  if (r == 0) middle(set);
  std::printf("  back: setjmp returned %d, kept %lld and %g (expected %lld and %g)\n", r, a, d, argc * 1234567LL,
              argc * 2.5);
  return 0;
}
