// The not-implemented signal's two ways back to the place a hook or the
// harness marked (REPLAY.md "C++ objects and constructors", the signal):
// setjmp and longjmp, or, on Windows, a context RtlCaptureContext captured,
// which RtlRestoreContext restores without unwinding. The calibration program
// tries each (calibrate.cpp); a view uses the one its calibration chose,
// REPLAY_JUMP_CONTEXT in its calibration header.

#pragma once

#include <csetjmp>
#include <cstddef>

namespace replay {

/** A place marked with setjmp. */
struct SetjmpMark {
  std::jmp_buf buf;
};

/** Marks a place, as setjmp does: 0 now, and nonzero when a jump comes back to it. */
#define REPLAY_MARK_SETJMP(m) setjmp((m).buf)

/** Jumps back to a place marked with REPLAY_MARK_SETJMP, with longjmp. */
[[noreturn]] void jump_setjmp(SetjmpMark& m);

#if defined(_WIN32)
/** Room for a CONTEXT, of the largest kind Replay is built for, x64's (replay_jump.cpp checks). */
constexpr std::size_t kContextSize = 1232;

/** A place marked with a context RtlCaptureContext captured. */
struct ContextMark {
  alignas(16) unsigned char context[kContextSize];
  volatile int jumped = 0;
};

/** RtlCaptureContext, through a pointer, so that this header needn't include windows.h (replay_jump.cpp). */
extern void (*const capture_context)(void* context);

/**
 * Marks a place: 0 now, and nonzero when a jump comes back to it. Expand it in
 * the function whose frame stays alive while the code it protects runs, never
 * in a helper that returns first.
 */
#define REPLAY_MARK_CONTEXT(m) ((m).jumped = 0, ::replay::capture_context((m).context), (m).jumped)

/** Jumps back to a place marked with REPLAY_MARK_CONTEXT: RtlRestoreContext, with no exception record. */
[[noreturn]] void jump_context(ContextMark& m);
#endif

}  // namespace replay
