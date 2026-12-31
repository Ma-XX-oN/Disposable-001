# The C++ part of the case graph (replay-proof/CMakeLists.txt): the parts
# cases share, each made once, and replay_cpp_case(), which adds one case that
# compiles only its runner, links, and runs. Flags as in cpp/src/CMakeLists.txt,
# the build a case through its recording's commands uses.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")  # frida-gum.lib is built against /MT

set(REPLAY_HOME ${PROOF}/cpp/replay)
set(CPP_SRC ${PROOF}/cpp/src)
set(CPP_STAGES ${PROOF}/cpp/stages)

if(MSVC)
  list(APPEND TAGS msvc)
elseif(WIN32)
  list(APPEND TAGS mingw)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  list(APPEND TAGS gcc)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  list(APPEND TAGS clang)
endif()

# frida-gum's devkit, as build.py finds or downloads it, and on MinGW the DLL
# build.py builds from it with MSVC: both made now, before any node needs them.
set(ENV{REPLAY_HOME} ${REPLAY_HOME})
set(probe "import sys; sys.path.insert(0, r'${CPP_SRC}'); import build; kit = build.devkit(); print(kit)")
if(WIN32 AND NOT MSVC)
  string(APPEND probe "; print(build.shim(kit))")
endif()
execute_process(COMMAND ${Python3_EXECUTABLE} -c "${probe}" OUTPUT_VARIABLE kits ERROR_VARIABLE kits_err
                OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "frida-gum's devkit: ${kits}${kits_err}")
endif()
string(REPLACE "\n" ";" kits "${kits}")
list(GET kits 0 FRIDA_DEVKIT)
if(WIN32 AND NOT MSVC)
  list(GET kits 1 FRIDA_SHIM)
endif()

if(MSVC)
  set(NO_OPT /Od /Ob0)
else()
  set(NO_OPT -O0 -fno-inline)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    list(APPEND NO_OPT -fno-ipa-stack-alignment)
  endif()
endif()

set(CODE fixed_array.cpp stack.cpp connection.cpp ticket.cpp pool.cpp client.cpp keeper.cpp meter.cpp gauge.cpp depot.cpp borrower.cpp
         kinds.cpp recorder.cpp geo.cpp plan.cpp chooser.cpp shop.cpp shelf.cpp maker.cpp worker.cpp)
find_package(Threads REQUIRED)  # Worker's std::thread and std::async

# Proof only, to time the build: each code state as a shared library the
# cases' programs link to, instead of object files linked into each. Built,
# not run: Replay looks the code's functions up in the executable only.
option(REPLAY_PROOF_CODE_SHARED "Proof only: each code state as a shared library, to time the build" OFF)

# Compiled as a view's runner: Replay's headers, the view's calibration, and in the implementation view frida-gum's.
function(replay_flags target view)
  target_include_directories(${target} PRIVATE ${REPLAY_HOME} ${CAL_DIR})
  target_compile_definitions(${target} PRIVATE "REPLAY_CALIBRATION=\"replay_calibration_${view}.h\"")
  target_compile_options(${target} PRIVATE ${NO_OPT})
  if(MSVC)
    target_compile_options(${target} PRIVATE /Zi)
  endif()
  if(view STREQUAL "implementation")
    target_compile_definitions(${target} PRIVATE REPLAY_INTERCEPT=1)
    target_include_directories(${target} PRIVATE ${FRIDA_DEVKIT})
  endif()
endfunction()

function(replay_link target view)
  target_link_libraries(${target} PRIVATE Threads::Threads)
  if(MSVC)
    target_link_options(${target} PRIVATE /DEBUG /INCREMENTAL:NO /OPT:NOREF /OPT:NOICF)
    target_link_libraries(${target} PRIVATE dbghelp)
  elseif(WIN32)  # MinGW: symbols.cpp names functions from the executable's COFF symbol table
    target_link_libraries(${target} PRIVATE dbghelp)
  elseif(NOT APPLE)
    target_link_options(${target} PRIVATE -rdynamic)  # dladdr() names the executable's functions
    target_link_libraries(${target} PRIVATE dl)
  endif()
  if(view STREQUAL "implementation")
    if(MSVC)
      target_link_libraries(${target} PRIVATE ${FRIDA_DEVKIT}/frida-gum.lib)
    elseif(WIN32)
      # MinGW can't link frida-gum's MSVC-built library, but can call its C
      # functions in a DLL built from it with MSVC, which goes beside the program.
      target_link_libraries(${target} PRIVATE ${FRIDA_SHIM}/fridashim.lib)
      add_custom_command(TARGET ${target} POST_BUILD
                         COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FRIDA_SHIM}/fridashim.dll
                                 $<TARGET_FILE_DIR:${target}>)
    elseif(APPLE)
      target_link_libraries(${target} PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a resolv m dl)
    else()
      target_link_libraries(${target} PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a m resolv atomic dl rt pthread)
    endif()
  endif()
endfunction()

# Each view's calibration, made once by building the written code's view
# through build.py, which calibrates it; and Replay's engine for the view,
# compiled once, with it.
set(ENGINE ${REPLAY_HOME}/engine.cpp ${REPLAY_HOME}/symbols.cpp ${REPLAY_HOME}/replay_jump.cpp)
file(GLOB REPLAY_SOURCES ${REPLAY_HOME}/*.cpp ${REPLAY_HOME}/*.hpp ${REPLAY_HOME}/*.h ${REPLAY_HOME}/*.py
     ${REPLAY_HOME}/*.def ${REPLAY_HOME}/selfcheck/*)
file(GLOB CPP_SRC_FILES ${CPP_SRC}/*.cpp ${CPP_SRC}/*.h ${CPP_SRC}/*.py ${CPP_SRC}/CMakeLists.txt)
foreach(view surface implementation)
  add_custom_command(OUTPUT ${CAL_DIR}/replay_calibration_${view}.h
                     COMMAND ${CMAKE_COMMAND} -DMODE=calibrate -DLANG=cpp -DSRC=${CPP_SRC} -DVIEW=${view}
                             -DWORK=${WORK}/calibration-${view} -DHEADER=${CAL_DIR}/replay_calibration_${view}.h
                             -DPYTHON=${Python3_EXECUTABLE} -DREPLAY_HOME=${REPLAY_HOME} -P ${CONTROLLER}
                     DEPENDS ${REPLAY_SOURCES} ${CPP_SRC_FILES} ${CONTROLLER}
                     COMMENT "Calibrating the ${view} view")
  add_custom_target(calibration_${view} DEPENDS ${CAL_DIR}/replay_calibration_${view}.h)
  if(view STREQUAL "implementation")
    add_library(engine_${view} OBJECT ${ENGINE} ${REPLAY_HOME}/intercept.cpp)
  else()
    add_library(engine_${view} OBJECT ${ENGINE})
  endif()
  replay_flags(engine_${view} ${view})
  add_dependencies(engine_${view} calibration_${view})
endforeach()

# Each code state's code, compiled once: src/ with stages/<state>/ laid over
# it, copied now (CMake configures again when either changes).
file(GLOB_RECURSE copied ${CPP_SRC}/* ${CPP_STAGES}/*)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${copied})
function(state_code state)
  if(TARGET code_${state})
    return()
  endif()
  set(dir ${CMAKE_BINARY_DIR}/states/${state})
  file(REMOVE_RECURSE ${dir})
  file(COPY ${CPP_SRC}/ DESTINATION ${dir})
  if(NOT state STREQUAL "written")
    # file(COPY) skips a file whose copy has the same timestamp, as a checkout
    # gives src/ and stages/ alike, so each file laid over is copied by name.
    file(GLOB_RECURSE over RELATIVE ${CPP_STAGES}/${state} ${CPP_STAGES}/${state}/*)
    foreach(f ${over})
      file(COPY_FILE ${CPP_STAGES}/${state}/${f} ${dir}/${f})
    endforeach()
  endif()
  list(TRANSFORM CODE PREPEND ${dir}/ OUTPUT_VARIABLE files)
  if(REPLAY_PROOF_CODE_SHARED)
    add_library(code_${state} SHARED ${files})
    set_target_properties(code_${state} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
  else()
    add_library(code_${state} OBJECT ${files})
  endif()
  target_include_directories(code_${state} PRIVATE ${REPLAY_HOME})
  target_compile_options(code_${state} PRIVATE ${NO_OPT})
  target_link_libraries(code_${state} PRIVATE Threads::Threads)  # its compile flags, as -pthread; a shared one links it
endfunction()

# One case the graph builds: its runner, compiled with the header generated from
# its recording against the state's code, linked with what's shared, and run.
function(replay_cpp_case id state rec view checks)
  state_code(${state})
  set(dir ${CMAKE_BINARY_DIR}/states/${state})
  set(gen ${CMAKE_BINARY_DIR}/gen/${id})
  add_custom_command(OUTPUT ${gen}/replay_generated_${view}.h
                     COMMAND ${Python3_EXECUTABLE} ${REPLAY_HOME}/replay_gen.py ${rec} ${view}
                             ${gen}/replay_generated_${view}.h
                     DEPENDS ${rec} ${REPLAY_HOME}/replay_gen.py)
  # Each of the recording's imports compiled on its own, as build.py does.
  file(READ ${rec} text)
  string(FIND "${text}" "\n" eol)
  string(SUBSTRING "${text}" 0 ${eol} config)
  string(JSON n ERROR_VARIABLE none LENGTH "${config}" imports)
  file(MAKE_DIRECTORY ${gen})
  set(imports)
  if(none OR n EQUAL 0)
    file(WRITE ${gen}/import_check_0.cpp "// no imports\n")
    list(APPEND imports ${gen}/import_check_0.cpp)
  else()
    math(EXPR last "${n} - 1")
    foreach(k RANGE ${last})
      string(JSON line GET "${config}" imports ${k})
      file(WRITE ${gen}/import_check_${k}.cpp "${line}\n")
      list(APPEND imports ${gen}/import_check_${k}.cpp)
    endforeach()
  endif()
  add_library(imports_${id} OBJECT ${imports})
  target_include_directories(imports_${id} PRIVATE ${REPLAY_HOME} ${dir})

  if(REPLAY_PROOF_CODE_SHARED)
    add_executable(${id} ${REPLAY_HOME}/runner.cpp ${gen}/replay_generated_${view}.h
                   $<TARGET_OBJECTS:engine_${view}>)
    target_link_libraries(${id} PRIVATE code_${state})
  else()
    add_executable(${id} ${REPLAY_HOME}/runner.cpp ${gen}/replay_generated_${view}.h
                   $<TARGET_OBJECTS:engine_${view}> $<TARGET_OBJECTS:code_${state}>)
  endif()
  replay_flags(${id} ${view})
  target_include_directories(${id} PRIVATE ${dir} ${gen})
  target_compile_definitions(${id} PRIVATE "REPLAY_GENERATED=\"replay_generated_${view}.h\"")
  replay_link(${id} ${view})
  add_dependencies(${id} imports_${id} calibration_${view})
  set_target_properties(${id} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/${id})

  add_custom_command(OUTPUT ${OUT}/${id}.done
                     COMMAND ${CMAKE_COMMAND} -DMODE=exe -DLANG=cpp -DEXE=$<TARGET_FILE:${id}> -DRECORDING=${rec}
                             -DOUT=${OUT}/${id} -DRUNDIR=${RUNS}/${id} -DCHECKS=${checks}
                             -DREPLAY_HOME=${REPLAY_HOME} -P ${CONTROLLER}
                     DEPENDS ${id} ${CONTROLLER}
                     COMMENT "Running case ${id}")
  set_property(GLOBAL APPEND PROPERTY REPLAY_OUTPUTS ${OUT}/${id}.done)
endfunction()
