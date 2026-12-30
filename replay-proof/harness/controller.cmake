# The proof's controller (REPLAY.md "Build and run protocol"), run by CMake as
# a script for one node of the case graph:
#
#   cmake -DMODE=<mode> ... -P controller.cmake
#
# MODE=exe: runs a case's executable, which the case graph built, in RUNDIR.
# MODE=protocol: makes WORK a working copy of SRC with STAGES/STATE laid over
#   it, and runs the VIEW's `build` (if any) and `run` from the recording's
#   configuration line there, as the protocol says: each an argument array run
#   without a shell, from the view's `cwd`, with REPLAY_RECORDING and
#   REPLAY_RESULT set, the result file deleted before each.
# MODE=production: runs production_check.py in a working copy of SRC.
# MODE=calibrate: builds the written code's VIEW in a working copy through
#   build.py, which calibrates the view's toolchain, and copies the calibration
#   header it wrote to HEADER; fails the build if it can't.
#
# Every mode but calibrate writes what the last command did beside OUT:
# OUT.result.json (Replay's result, if any), OUT.step (build or run), OUT.exit,
# OUT.stdout and OUT.stderr; with CHECKS, after a run, the same again without
# the check calls (REPLAY_CHECKS=0) as OUT.nochecks.*. It always ends well,
# whatever the case's outcome, and touches OUT.done last: harness/judge.py
# judges the outputs. LANG is cpp or python; REPLAY_HOME or PYTHON_HOME gives
# the language's Replay; ENVFILE, a script setting the case's own environment.

if(LANG STREQUAL "cpp")
  set(ENV{REPLAY_HOME} "${REPLAY_HOME}")
elseif(MODE STREQUAL "production")
  unset(ENV{PYTHONPATH})  # the production check imports nothing of Replay's
else()
  set(ENV{PYTHONPATH} "${PYTHON_HOME}")
  set(ENV{PYTHONDONTWRITEBYTECODE} 1)
endif()
if(ENVFILE AND NOT ENVFILE STREQUAL "none")
  include("${ENVFILE}")
endif()

# A fresh working copy of SRC, with stages/<state>/ laid over it file by file
# (file(COPY) skips a file whose copy has the same timestamp, as a checkout
# gives src/ and stages/ alike).
function(working_copy state)
  file(REMOVE_RECURSE "${WORK}")
  file(COPY "${SRC}/" DESTINATION "${WORK}")
  if(NOT state STREQUAL "written")
    file(GLOB_RECURSE over RELATIVE "${STAGES}/${state}" "${STAGES}/${state}/*")
    foreach(f ${over})
      file(COPY_FILE "${STAGES}/${state}/${f}" "${WORK}/${f}")
    endforeach()
  endif()
endfunction()

# Runs a command in `dir`, writing its exit status, output and errors beside `prefix`.
function(run_step step prefix dir)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${dir}" RESULT_VARIABLE rc
                  OUTPUT_FILE "${prefix}.stdout" ERROR_FILE "${prefix}.stderr")
  file(WRITE "${prefix}.exit" "${rc}")
  file(WRITE "${prefix}.step" "${step}")
  set(rc "${rc}" PARENT_SCOPE)
endfunction()

# A command of the view's configuration, an argument array, as a CMake list in `out`; empty if absent.
function(view_command out config view key)
  set(cmd)
  string(JSON n ERROR_VARIABLE absent LENGTH "${config}" ${view} ${key})
  if(NOT absent AND n GREATER 0)
    math(EXPR last "${n} - 1")
    foreach(k RANGE ${last})
      string(JSON arg GET "${config}" ${view} ${key} ${k})
      list(APPEND cmd "${arg}")
    endforeach()
  endif()
  set(${out} "${cmd}" PARENT_SCOPE)
endfunction()

if(MODE STREQUAL "exe")
  file(REMOVE_RECURSE "${RUNDIR}")
  file(MAKE_DIRECTORY "${RUNDIR}")
  set(ENV{REPLAY_RECORDING} "${RECORDING}")
  set(ENV{REPLAY_RESULT} "${OUT}.result.json")
  file(REMOVE "${OUT}.result.json")
  run_step(run "${OUT}" "${RUNDIR}" "${EXE}")
  if(CHECKS)
    set(ENV{REPLAY_CHECKS} 0)
    set(ENV{REPLAY_RESULT} "${OUT}.nochecks.result.json")
    file(REMOVE "${OUT}.nochecks.result.json")
    run_step(run "${OUT}.nochecks" "${RUNDIR}" "${EXE}")
  endif()

elseif(MODE STREQUAL "protocol")
  working_copy("${STATE}")
  set(recording "${WORK}/recordings/${RECORDING}.jsonl")
  file(READ "${recording}" text)
  string(FIND "${text}" "\n" eol)
  string(SUBSTRING "${text}" 0 ${eol} config)
  string(JSON cwd ERROR_VARIABLE none GET "${config}" ${VIEW} cwd)
  if(none)
    set(cwd ".")
  endif()
  set(dir "${WORK}/${cwd}")
  view_command(build "${config}" ${VIEW} build)
  view_command(run "${config}" ${VIEW} run)
  set(ENV{REPLAY_RECORDING} "${recording}")
  set(ENV{REPLAY_RESULT} "${OUT}.result.json")
  set(rc 0)
  if(build)
    file(REMOVE "${OUT}.result.json")
    run_step(build "${OUT}" "${dir}" ${build})
  endif()
  if(rc STREQUAL "0")
    file(REMOVE "${OUT}.result.json")
    run_step(run "${OUT}" "${dir}" ${run})
    if(CHECKS)
      set(ENV{REPLAY_CHECKS} 0)
      set(ENV{REPLAY_RESULT} "${OUT}.nochecks.result.json")
      file(REMOVE "${OUT}.nochecks.result.json")
      run_step(run "${OUT}.nochecks" "${dir}" ${run})
    endif()
  endif()

elseif(MODE STREQUAL "production")
  working_copy(written)
  run_step(run "${OUT}" "${WORK}" "${PYTHON}" production_check.py)

elseif(MODE STREQUAL "calibrate")
  working_copy(written)
  set(ENV{REPLAY_RECORDING} "${WORK}/recordings/stack.jsonl")
  set(ENV{REPLAY_RESULT} "${WORK}/build-result.json")
  execute_process(COMMAND "${PYTHON}" build.py ${VIEW} WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE rc
                  OUTPUT_VARIABLE out ERROR_VARIABLE out)
  set(header "${WORK}/build/generated/replay_calibration_${VIEW}.h")
  if(NOT rc STREQUAL "0" OR NOT EXISTS "${header}")
    string(LENGTH "${out}" n)
    if(n GREATER 4000)
      math(EXPR from "${n} - 4000")
      string(SUBSTRING "${out}" ${from} -1 out)
    endif()
    message(FATAL_ERROR "calibrating the ${VIEW} view failed (exit ${rc}):\n${out}")
  endif()
  file(COPY_FILE "${header}" "${HEADER}")
  return()

else()
  message(FATAL_ERROR "controller.cmake: no MODE ${MODE}")
endif()
file(TOUCH "${OUT}.done")
