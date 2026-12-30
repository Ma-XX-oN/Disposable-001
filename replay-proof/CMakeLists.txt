# The Replay proof's cases as one build: every case's result is a file the
# build makes, so the build tool runs the cases in parallel and does what they
# share once. For C++, each code state's code is compiled once, Replay's
# engine and the toolchain's calibration once per view; each case compiles
# only its runner, with the header generated from its recording, links, and
# runs. A case run through its recording's own commands instead: every Python
# case, and the C++ cases whose build is what they test. The `check` target
# then judges every case (harness/judge.py), from the cases in
# harness/cases-<lang>.jsonl.
#
#   cmake -S replay-proof -B <dir> -G Ninja [-DREPLAY_LANGS=cpp|python]
#   cmake --build <dir> --target check

cmake_minimum_required(VERSION 3.21)  # file(COPY_FILE)
project(replay_proof_cases LANGUAGES NONE)

set(REPLAY_LANGS "cpp;python" CACHE STRING "The languages whose cases are built and run")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(PROOF ${CMAKE_CURRENT_SOURCE_DIR})
set(HARNESS ${PROOF}/harness)
set(OUT ${CMAKE_BINARY_DIR}/outputs)
set(RUNS ${CMAKE_BINARY_DIR}/runs)
set(WORK ${CMAKE_BINARY_DIR}/work)
set(CAL_DIR ${CMAKE_BINARY_DIR}/calibration)
file(MAKE_DIRECTORY ${OUT})
set(CONTROLLER ${HARNESS}/controller.cmake)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HARNESS}/cases.py ${HARNESS}/list_cases.py)

# The toolchain's tags, which choose a case's overrides (harness/cases.py).
if(CMAKE_HOST_WIN32)
  set(TAGS windows)
elseif(CMAKE_HOST_APPLE)
  set(TAGS macos)
else()
  set(TAGS linux)
endif()
if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
  list(APPEND TAGS arm64)
else()
  list(APPEND TAGS x64)
endif()

if("cpp" IN_LIST REPLAY_LANGS)
  enable_language(CXX)
  include(${HARNESS}/cpp.cmake)
endif()

function(replay_case lang id state recording view how checks envfile)
  set(src ${PROOF}/${lang}/src)
  set(rec ${src}/recordings/${recording}.jsonl)
  if(how STREQUAL "graph")
    replay_cpp_case(${id} ${state} ${rec} ${view} ${checks})
    return()
  endif()
  file(GLOB_RECURSE stage_files ${PROOF}/${lang}/stages/${state}/*)
  set(depends ${CONTROLLER} ${rec} ${LANG_FILES_${lang}} ${stage_files})
  if(NOT envfile STREQUAL "none")
    list(APPEND depends ${envfile})
  endif()
  if(lang STREQUAL "cpp")
    list(APPEND depends ${CAL_DIR}/replay_calibration_${view}.h)  # its calibration, made once, before it
  endif()
  add_custom_command(OUTPUT ${OUT}/${id}.done
                     COMMAND ${CMAKE_COMMAND} -DMODE=protocol -DLANG=${lang} -DSRC=${src}
                             -DSTAGES=${PROOF}/${lang}/stages -DSTATE=${state} -DRECORDING=${recording} -DVIEW=${view}
                             -DWORK=${WORK}/${id} -DOUT=${OUT}/${id} -DCHECKS=${checks} -DENVFILE=${envfile}
                             -DREPLAY_HOME=${PROOF}/cpp/replay -DPYTHON_HOME=${PROOF}/python -P ${CONTROLLER}
                     DEPENDS ${depends}
                     COMMENT "Case ${id} (${lang}), through its recording's commands")
  set_property(GLOBAL APPEND PROPERTY REPLAY_OUTPUTS ${OUT}/${id}.done)
endfunction()

function(replay_production lang id)
  add_custom_command(OUTPUT ${OUT}/${id}.done
                     COMMAND ${CMAKE_COMMAND} -DMODE=production -DLANG=${lang} -DSRC=${PROOF}/${lang}/src
                             -DWORK=${WORK}/${id} -DOUT=${OUT}/${id} -DPYTHON=${Python3_EXECUTABLE}
                             -DREPLAY_HOME=${PROOF}/cpp/replay -P ${CONTROLLER}
                     DEPENDS ${CONTROLLER} ${LANG_FILES_${lang}}
                     COMMENT "Case ${id} (${lang}), the production check")
  set_property(GLOBAL APPEND PROPERTY REPLAY_OUTPUTS ${OUT}/${id}.done)
endfunction()

string(REPLACE ";" " " tags "${TAGS}")
foreach(lang ${REPLAY_LANGS})
  file(GLOB_RECURSE LANG_FILES_${lang} ${PROOF}/${lang}/src/* ${PROOF}/${lang}/replay/*)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HARNESS}/cases-${lang}.jsonl)
  execute_process(COMMAND ${Python3_EXECUTABLE} ${HARNESS}/list_cases.py ${lang} "${tags}"
                          ${CMAKE_BINARY_DIR}/cases-${lang}.cmake ${CMAKE_BINARY_DIR}/env
                  RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "harness/list_cases.py ${lang} failed")
  endif()
  include(${CMAKE_BINARY_DIR}/cases-${lang}.cmake)
endforeach()

get_property(outputs GLOBAL PROPERTY REPLAY_OUTPUTS)
add_custom_target(check
                  COMMAND ${Python3_EXECUTABLE} ${HARNESS}/judge.py "${tags}" ${OUT} ${RUNS} ${WORK} ${REPLAY_LANGS}
                  DEPENDS ${outputs} ${HARNESS}/judge.py
                  COMMENT "Judging every case"
                  USES_TERMINAL)
