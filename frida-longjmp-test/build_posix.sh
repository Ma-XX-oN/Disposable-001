#!/bin/bash
# Build and run the "not implemented, without C++ exceptions" test on Linux or
# macOS: fetch frida-gum's devkit, build the driver with each compiler, build
# the code under test with the same compiler at -O0 with inlining off, with and
# without C++ exceptions, and run the driver against each build. Each log is
# printed and kept as run-*.log.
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

status=0
for pair in $1; do
  name=${pair%%:*}; cxx=${pair#*:}
  if ! command -v "$cxx" > /dev/null; then echo "== $name: $cxx not found, skipped"; continue; fi
  echo "== $name: $($cxx --version | head -1)"
  $cxx -std=c++17 -O0 -g -I devkit driver.cpp devkit/libfrida-gum.a $LIBS -o driver-$name \
    || { echo "$name: DRIVER BUILD FAILED"; status=1; continue; }
  for v in O0:-O0 O0-noexc:-O0_-fno-exceptions; do
    tag=${v%%:*}; flags=${v#*:}; flags=${flags//_/ }
    lib=$name-$tag.$EXT
    # shellcheck disable=SC2086
    if ! $cxx -std=c++17 -fno-inline -g -fPIC $SHARED $flags -o $lib skeletons.cpp; then
      echo "$name-$tag: BUILD FAILED"
      status=1
      continue
    fi
    ./driver-$name ./$lib > run-$name-$tag.log 2>&1
    rc=$?
    echo "$name-$tag: exit $rc, $(tail -1 run-$name-$tag.log)"
    [ $rc -eq 0 ] || status=1
  done
done

for log in run-*.log; do
  echo
  echo "################ $log"
  cat "$log"
done
exit $status
