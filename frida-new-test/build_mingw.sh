#!/bin/bash
# Build the code under test with MinGW GCC and MinGW Clang, inlining off:
#   O2   -O2
#   O2p  -O2 with 16 bytes of NOPs at every function entry, so frida-gum's
#        patch always fits and an entry is never a jump
#   O2r  -O2 without GCC's interprocedural register allocation (GCC only)
#   O0   -O0
# GCC's symbols stay in the COFF symbol table; Clang writes a PDB.
cd "$(dirname "$0")"
GCC=/c/msys64/mingw64/bin
CLANG=/c/msys64/clang64/bin
PATH=$GCC:$PATH g++ --version | head -1
PATH=$CLANG:$PATH clang++ --version | head -1
gcc_build() {  # name flags...
  local name=$1; shift
  PATH=$GCC:$PATH g++ -std=c++17 -fno-inline -g -shared -static-libgcc -static-libstdc++ "$@" \
    -o gcc-$name.dll cases.cpp || echo "gcc-$name: BUILD FAILED"
}
clang_build() {  # name flags...
  local name=$1; shift
  PATH=$CLANG:$PATH clang++ -std=c++17 -fno-inline -gcodeview -shared -static "$@" \
    -Wl,--pdb=clang-$name.pdb -o clang-$name.dll cases.cpp || echo "clang-$name: BUILD FAILED"
}
gcc_build O2 -O2
gcc_build O2p -O2 -fpatchable-function-entry=16
gcc_build O2r -O2 -fno-ipa-ra
gcc_build O0 -O0
clang_build O2 -O2
clang_build O2p -O2 -fpatchable-function-entry=16
clang_build O0 -O0
ls -l *.dll
