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

void jump_setjmp(SetjmpMark& m) { std::longjmp(m.buf, 1); }

#if defined(_WIN32)
static_assert(sizeof(CONTEXT) <= kContextSize && alignof(CONTEXT) <= 16, "ContextMark holds no CONTEXT");

void (*const capture_context)(void*) = reinterpret_cast<void (*)(void*)>(&RtlCaptureContext);

void jump_context(ContextMark& m) {
  m.jumped = 1;
  // With no exception record, the registers come back as RtlCaptureContext
  // took them, without unwinding, so no destructor of a frame left runs.
  RtlRestoreContext(reinterpret_cast<CONTEXT*>(m.context), nullptr);
  std::abort();  // not reached
}
#endif

}  // namespace replay
