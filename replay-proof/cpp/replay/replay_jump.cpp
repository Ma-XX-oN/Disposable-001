// The not-implemented signal's two ways back (replay_jump.hpp).

#include "replay_jump.hpp"

#include <csetjmp>
#include <cstdlib>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace replay {

void jump_longjmp(SetjmpMark& m) { std::longjmp(m.buf, 1); }

#if defined(_WIN32)
void jump_restore(SetjmpMark& m) {
  // Given a STATUS_LONGJUMP record, RtlRestoreContext copies the state setjmp
  // saved in the jump buffer into the context, and restores it without
  // unwinding, so no destructor of a frame left runs (Microsoft's page for
  // RtlRestoreContext; probes/msvc-arm64/record.cpp). Windows' longjmp would
  // unwind. The jump buffer has no return register: setjmp returns 1.
  CONTEXT ctx;
  RtlCaptureContext(&ctx);
#if defined(_M_ARM64) || defined(__aarch64__)
  ctx.X0 = 1;
#else
  ctx.Rax = 1;
#endif
  EXCEPTION_RECORD rec = {};
  rec.ExceptionCode = STATUS_LONGJUMP;
  rec.NumberParameters = 1;
  rec.ExceptionInformation[0] = reinterpret_cast<ULONG_PTR>(m.buf);
  RtlRestoreContext(&ctx, &rec);
  std::abort();  // not reached
}
#endif

}  // namespace replay
