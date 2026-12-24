// The recording's init.file: proof_setup() and proof_teardown() leave marker
// files, so the proof can see that both ran.

#pragma once

#include <cstdio>

inline void proof_mark(const char* file, const char* text) {
  if (std::FILE* f = std::fopen(file, "w")) {
    std::fputs(text, f);
    std::fclose(f);
  }
}

inline void proof_setup() { proof_mark("setup.marker", "setup ran\n"); }
inline void proof_teardown() { proof_mark("teardown.marker", "teardown ran\n"); }
