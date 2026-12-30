// The not-implemented signal's way back to the place a hook or the harness
// marked (REPLAY.md "C++ objects and constructors", the signal). The place is
// always marked with setjmp; the jump back is longjmp, or, on Windows,
// RtlRestoreContext given a STATUS_LONGJUMP record pointing at the jump
// buffer, which restores what setjmp saved without unwinding. The
// calibration program tries each (calibrate.cpp); a view uses the one its
// calibration chose, REPLAY_JUMP_RESTORE in its calibration header.

#pragma once

#include <csetjmp>

namespace replay {

/** A place marked with setjmp. */
struct SetjmpMark {
  std::jmp_buf buf;
};

/**
 * Marks a place, as setjmp does: 0 now, and nonzero when a jump comes back to
 * it. Expand it in the function whose frame stays alive while the code it
 * protects runs, never in a helper that returns first.
 */
#define REPLAY_MARK_SETJMP(m) setjmp((m).buf)

/** Jumps back to a place marked with REPLAY_MARK_SETJMP, with longjmp. */
[[noreturn]] void jump_longjmp(SetjmpMark& m);

#if defined(_WIN32)
/** Jumps back to a place marked with REPLAY_MARK_SETJMP: RtlRestoreContext, with a STATUS_LONGJUMP record. */
[[noreturn]] void jump_restore(SetjmpMark& m);
#endif

}  // namespace replay
