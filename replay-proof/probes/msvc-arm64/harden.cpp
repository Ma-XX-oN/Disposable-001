// Does the not-implemented signal's jump on Windows still work when the
// program is built with Control Flow Guard (/guard:cf), as compatible with a
// CET shadow stack (/CETCOMPAT, x64), and with EH continuation metadata
// (/guard:ehcont)? First it reports which of those Windows actually enforces
// on this process, since a shadow stack needs the processor's support too.
// Then, in a process of its own (the argument):
//
//   restore   Replay's jump: setjmp, then RtlRestoreContext given a
//             STATUS_LONGJUMP record pointing at the jump buffer
//   longjmp   the C runtime's longjmp, the jump buffer as setjmp left it
//   zeroed    longjmp with the jump buffer's Frame zeroed
//
// A local with a destructor in the frame the jump leaves says whether it
// unwound; "back" that the jump came back.
#include <windows.h>
#include <setjmp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

struct Noisy {
  ~Noisy() { std::puts("  a destructor ran"); }
};

static jmp_buf env;
static CONTEXT ctx;
static volatile bool never = false;

[[noreturn]] __declspec(noinline) void jump(const char* how) {
  if (never) throw 1;
  if (std::strcmp(how, "restore") == 0) {
    RtlCaptureContext(&ctx);
#if defined(_M_ARM64)
    ctx.X0 = 1;
#else
    ctx.Rax = 1;
#endif
    EXCEPTION_RECORD rec = {};
    rec.ExceptionCode = STATUS_LONGJUMP;
    rec.NumberParameters = 1;
    rec.ExceptionInformation[0] = reinterpret_cast<ULONG_PTR>(&env);
    RtlRestoreContext(&ctx, &rec);
  } else {
    if (std::strcmp(how, "zeroed") == 0) reinterpret_cast<_JUMP_BUFFER*>(&env)->Frame = 0;
    longjmp(env, 1);
  }
  std::abort();  // not reached
}

__declspec(noinline) void middle(const char* how) {
  Noisy n;
  jump(how);
}

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // nothing lost if it crashes
  const char* how = argc > 1 ? argv[1] : "restore";
  PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY ss = {};
  PROCESS_MITIGATION_CONTROL_FLOW_GUARD_POLICY cfg = {};
  BOOL ss_ok = GetProcessMitigationPolicy(GetCurrentProcess(), ProcessUserShadowStackPolicy, &ss, sizeof ss);
  BOOL cfg_ok = GetProcessMitigationPolicy(GetCurrentProcess(), ProcessControlFlowGuardPolicy, &cfg, sizeof cfg);
  std::printf("%s: shadow stack %s%s, Control Flow Guard %s\n", how,
              !ss_ok ? "unknown" : ss.EnableUserShadowStack ? "enforced" : "off",
              ss_ok && ss.EnableUserShadowStackStrictMode ? " (strict)" : "",
              !cfg_ok ? "unknown" : cfg.EnableControlFlowGuard ? "enforced" : "off");
  if (setjmp(env) == 0) middle(how);
  std::puts("  back");
  return 0;
}
