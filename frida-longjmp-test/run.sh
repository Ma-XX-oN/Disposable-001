#!/bin/bash
# Run the driver against each Windows build, keeping each log.
cd "$(dirname "$0")"
for dll in msvc-Od msvc-Od-noexc gcc-O0 gcc-O0-noexc clang-O0 clang-O0-noexc; do
  [ -f $dll.dll ] || { echo "$dll: not built"; continue; }
  ./driver.exe $dll.dll > run-$dll.log 2>&1
  echo "$dll: exit $?, $(tail -1 run-$dll.log)"
done
