// Registers as frida-gum reports a call arriving at a hooked function: read by
// the implementation view's hooks (intercept.cpp) and by the calibration
// program that measures what they mean (calibrate.cpp). Include after
// frida-gum.h.

#pragma once

#include "replay_abi.hpp"

namespace replay {

/** Register `k` of abi::kRegisterNames as the call arrived. */
inline guint64 register_value(const GumCpuContext* c, int k) {
#if defined(__x86_64__) || defined(_M_X64)
  switch (k) {
    case 0: return c->rdi;
    case 1: return c->rsi;
    case 2: return c->rdx;
    case 3: return c->rcx;
    case 4: return c->r8;
    case 5: return c->r9;
    default: return 0;
  }
#elif defined(__aarch64__) || defined(_M_ARM64)
  return k >= 0 && k < abi::kRegisterCount ? c->x[k] : 0;
#else
  (void)c, (void)k;
  return 0;
#endif
}

/** The stack pointer as the call arrived: on x86-64 it points at the return address. */
inline guint64 sp_of(const GumCpuContext* c) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return c->sp;
#else
  return c->rsp;
#endif
}

/** The first integer argument as the call arrived, by the C calling convention. */
inline guint64 first_arg(const GumCpuContext* c) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return c->x[0];
#elif defined(_WIN32)
  return c->rcx;
#else
  return c->rdi;
#endif
}

}  // namespace replay
