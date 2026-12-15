#!/bin/bash
# Build and run the "new T(...) or T(...)?" test on Linux or macOS: fetch
# frida-gum's devkit, build the code under test with each compiler and option
# set (inlining off throughout), build the driver with the same compiler, and
# run it against each build. Each log is printed and kept as run-*.log.
#
# Usage: build_posix.sh "<name>:<c++ compiler> ..."   e.g. "gcc:g++ clang:clang++"
set -u
cd "$(dirname "$0")"
VER=17.31.1
case "$(uname -s)-$(uname -m)" in
  Linux-x86_64) DK=linux-x86_64; EXT=so; SHARED=-shared; LIBS="-lm -lresolv -latomic -ldl -lrt -lpthread" ;;
  Darwin-arm64) DK=macos-arm64; EXT=dylib; SHARED=-dynamiclib; LIBS="-lresolv -lm -ldl" ;;
  *) echo "unsupported: $(uname -s)-$(uname -m)"; exit 2 ;;
esac
mkdir -p devkit
if [ ! -f devkit/frida-gum.h ]; then
  curl -sSfL "https://github.com/frida/frida/releases/download/$VER/frida-gum-devkit-$VER-$DK.tar.xz" \
    | tar -xJ -C devkit || { echo "devkit download failed"; exit 2; }
fi

for pair in $1; do
  name=${pair%%:*}; cxx=${pair#*:}
  if ! command -v "$cxx" > /dev/null; then echo "== $name: $cxx not found, skipped"; continue; fi
  echo "== $name: $($cxx --version | head -1)"
  $cxx -std=c++17 -O1 -g -I devkit driver.cpp devkit/libfrida-gum.a $LIBS -o driver-$name \
    || { echo "$name: DRIVER BUILD FAILED"; continue; }
  variants="O2:-O2 O2p:-O2_-fpatchable-function-entry=16 O0:-O0"
  [ "$name" = gcc ] && variants="O2:-O2 O2p:-O2_-fpatchable-function-entry=16 O2r:-O2_-fno-ipa-ra O0:-O0"
  for v in $variants; do
    tag=${v%%:*}; flags=${v#*:}; flags=${flags//_/ }
    lib=$name-$tag.$EXT
    # shellcheck disable=SC2086
    if ! $cxx -std=c++17 -fno-inline -g -fPIC $SHARED $flags -o $lib cases.cpp; then
      echo "$name-$tag: BUILD FAILED"
      continue
    fi
    ./driver-$name ./$lib > run-$name-$tag.log 2>&1
    echo "$name-$tag: exit $?, $(tail -1 run-$name-$tag.log)"
  done
done

for log in run-*.log; do
  echo
  echo "################ $log"
  cat "$log"
done
exit 0
