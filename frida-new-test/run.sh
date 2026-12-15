#!/bin/bash
# Run the driver against each Windows build, keeping each log.
cd "$(dirname "$0")"
for dll in msvc-O2 msvc-Od gcc-O2 gcc-O2p gcc-O2r gcc-O0 clang-O2 clang-O2p clang-O0; do
  [ -f $dll.dll ] || { echo "$dll: not built"; continue; }
  ./driver.exe $dll.dll > run-$dll.log 2>&1
  echo "$dll: exit $?, $(tail -1 run-$dll.log)"
done
