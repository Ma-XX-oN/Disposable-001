#!/usr/bin/env bash
# Debug only: build (not run) the C++ case graph with the code under test as
# object files and as shared libraries, each from clean and again after one
# changed code file, and print where each build's time went (ninja_times.py).
# Each variant calibrates afresh, so neither reuses the other's facts.
# Run from the repository's root, with CXX set, or on Windows in MSVC's
# developer environment.
set -u
py=$(python -c "import sys; print(sys.executable)")
compiler=()
if [ "${RUNNER_OS:-}" = Windows ]; then
  compiler=(-DCMAKE_CXX_COMPILER=cl)
fi
for shared in OFF ON; do
  dir=build-$shared
  opts=(-DREPLAY_PROOF_CODE_SHARED=$shared)
  if [ $shared = ON ]; then
    opts+=(-DCMAKE_LINK_DEPENDS_NO_SHARED=ON)  # programs don't relink when only a library's insides change
  fi
  rm -rf replay-proof/cpp/replay/.calibration "$dir"
  cmake -S replay-proof -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DREPLAY_LANGS=cpp \
        "-DPython3_EXECUTABLE=$py" ${compiler[@]+"${compiler[@]}"} "${opts[@]}" > "$dir-configure.log" 2>&1 ||
    { tail -40 "$dir-configure.log"; exit 1; }
  start=$(date +%s)
  cmake --build "$dir" > "$dir-build.log" 2>&1 || { grep -E -m 20 -i "error|FAILED" "$dir-build.log"; exit 1; }
  echo "== shared $shared, clean: wall $(( $(date +%s) - start )) s"
  "$py" replay-proof/probes/dll-time/ninja_times.py "$dir"
  lines=$(wc -l < "$dir/.ninja_log")
  echo "// changed" >> "$dir/states/written/stack.cpp"
  start=$(date +%s)
  cmake --build "$dir" > "$dir-rebuild.log" 2>&1 || { tail -40 "$dir-rebuild.log"; exit 1; }
  echo "== shared $shared, stack.cpp changed: wall $(( $(date +%s) - start )) s"
  "$py" replay-proof/probes/dll-time/ninja_times.py "$dir" $((lines + 1))
  rm -rf "$dir"
done
