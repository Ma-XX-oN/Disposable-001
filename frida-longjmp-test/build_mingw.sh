#!/bin/bash
# Build the code under test with MinGW GCC and MinGW Clang at -O0 with inlining
# off, with and without C++ exceptions. GCC's symbols stay in the COFF symbol
# table; Clang writes a PDB.
cd "$(dirname "$0")"
GCC=/c/msys64/mingw64/bin
CLANG=/c/msys64/clang64/bin
PATH=$GCC:$PATH g++ --version | head -1
PATH=$CLANG:$PATH clang++ --version | head -1
gcc_build() {  # name flags...
  local name=$1; shift
  PATH=$GCC:$PATH g++ -std=c++17 -O0 -fno-inline -g -shared -static-libgcc -static-libstdc++ "$@" \
    -o gcc-$name.dll skeletons.cpp || echo "gcc-$name: BUILD FAILED"
}
clang_build() {  # name flags...
  local name=$1; shift
  PATH=$CLANG:$PATH clang++ -std=c++17 -O0 -fno-inline -gcodeview -shared -static "$@" \
    -Wl,--pdb=clang-$name.pdb -o clang-$name.dll skeletons.cpp || echo "clang-$name: BUILD FAILED"
}
gcc_build O0
gcc_build O0-noexc -fno-exceptions
clang_build O0
clang_build O0-noexc -fno-exceptions
ls -l *.dll
