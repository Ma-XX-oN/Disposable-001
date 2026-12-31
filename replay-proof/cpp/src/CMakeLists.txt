cmake_minimum_required(VERSION 3.20)
project(replay_proof CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# frida-gum.lib is built against the static runtime (/MT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(REPLAY_HOME "" CACHE PATH "Replay's C++ files")
set(FRIDA_DEVKIT "" CACHE PATH "Directory of the unpacked frida-gum devkit")
set(FRIDA_VERSION "" CACHE STRING "frida-gum's version, part of the calibration's toolchain fingerprint")
set(FRIDA_SHIM "" CACHE PATH "MinGW: directory of fridashim.dll and its import library, which build.py makes")
set(GENERATED_DIR "" CACHE PATH "Where build.py writes the headers generated from the recording")
# Proof only: build GCC's views without -fno-ipa-stack-alignment, so that the
# calibration finds calls within a file misaligned and makes the hooks realign
# their stack.
option(KEEP_IPA_STACK_ALIGNMENT "Proof only: leave GCC's -fipa-stack-alignment on" OFF)

foreach(config "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${CMAKE_SOURCE_DIR}/bin)
endforeach()

set(CODE fixed_array.cpp stack.cpp connection.cpp ticket.cpp pool.cpp client.cpp keeper.cpp meter.cpp gauge.cpp depot.cpp borrower.cpp
         kinds.cpp recorder.cpp geo.cpp plan.cpp chooser.cpp shop.cpp shelf.cpp maker.cpp worker.cpp)
find_package(Threads REQUIRED)  # Worker's std::thread and std::async
# Both views are built without optimisation or inlining: the implementation
# view so that every call can be hooked, and both so that a skeleton's call
# to replay_not_implemented() isn't a tail call, which would hide the
# function that raised the signal.
if(MSVC)
  set(NO_OPT /Od /Ob0)
else()
  set(NO_OPT -O0 -fno-inline)
  # GCC calls a function it has compiled in the same file with only the stack
  # alignment that function needs (-fipa-stack-alignment, on by default), and
  # a hook that replaces it needs the ABI's 16 bytes: without this, Ubuntu's
  # GCC 13 and 14 called Slots::operator[](int) from Shelf::push with rsp 8
  # off, and its hook faulted on an aligned SSE store. Replay's calibration
  # checks it, and makes the hooks realign their stack where it's left on.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT KEEP_IPA_STACK_ALIGNMENT)
    list(APPEND NO_OPT -fno-ipa-stack-alignment)
  endif()
endif()

# Production: the shipped program, optimised, with nothing from Replay.
add_executable(production production_main.cpp ${CODE})
target_include_directories(production PRIVATE ${REPLAY_HOME})
target_link_libraries(production PRIVATE Threads::Threads)

# What every runner of Replay's needs: a view's, and the self-check's.
function(replay_runner target generated calibration)
  target_include_directories(${target} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR} ${GENERATED_DIR})
  target_compile_definitions(${target} PRIVATE "REPLAY_GENERATED=\"${generated}\""
                                               "REPLAY_CALIBRATION=\"${calibration}\"")
  target_compile_options(${target} PRIVATE ${NO_OPT})
  target_link_libraries(${target} PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(${target} PRIVATE /Zi)
    target_link_options(${target} PRIVATE /DEBUG /INCREMENTAL:NO /OPT:NOREF /OPT:NOICF)
    target_link_libraries(${target} PRIVATE dbghelp)
  elseif(WIN32)  # MinGW: symbols.cpp names functions from the executable's COFF symbol table
    target_link_libraries(${target} PRIVATE dbghelp)
  elseif(NOT APPLE)
    target_link_options(${target} PRIVATE -rdynamic)  # dladdr() names the executable's functions
    target_link_libraries(${target} PRIVATE dl)
  endif()
endfunction()

set(RUNNER ${REPLAY_HOME}/runner.cpp ${REPLAY_HOME}/engine.cpp ${REPLAY_HOME}/symbols.cpp ${REPLAY_HOME}/replay_jump.cpp)

foreach(view surface implementation)
  # The code under test on its own first, so that its own errors are INCOMPLETE.
  add_library(code_${view} OBJECT ${CODE})
  target_include_directories(code_${view} PRIVATE ${REPLAY_HOME})
  target_link_libraries(code_${view} PRIVATE Threads::Threads)  # its compile flags, as -pthread
  target_compile_options(code_${view} PRIVATE ${NO_OPT})

  # Each of the recording's imports on its own too, written by build.py.
  file(GLOB IMPORT_CHECKS ${GENERATED_DIR}/import_check_*.cpp)
  add_library(imports_${view} OBJECT ${IMPORT_CHECKS})
  target_include_directories(imports_${view} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR})

  # Replay's calibration program, with the view's compiler and flags (REPLAY.md
  # "C++ objects and constructors", Calibration). build.py has calibrate.py
  # build and run it when the facts for this toolchain aren't kept yet;
  # calibrate.py writes the header the view's runner is compiled with. The
  # toolchain file is what its facts are kept by.
  add_executable(calibrate_${view} ${REPLAY_HOME}/calibrate.cpp ${REPLAY_HOME}/replay_jump.cpp)
  target_include_directories(calibrate_${view} PRIVATE ${REPLAY_HOME})
  target_compile_options(calibrate_${view} PRIVATE ${NO_OPT})
  if(MSVC)
    target_compile_options(calibrate_${view} PRIVATE /bigobj)
    target_link_options(calibrate_${view} PRIVATE /INCREMENTAL:NO /OPT:NOREF /OPT:NOICF)
  elseif(WIN32)
    target_compile_options(calibrate_${view} PRIVATE -Wa,-mbig-obj)
  endif()
  if(view STREQUAL "implementation")
    set(frida ${FRIDA_VERSION})
  else()
    set(frida "")
  endif()
  string(JOIN " " flags ${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELWITHDEBINFO} ${NO_OPT})
  file(WRITE ${GENERATED_DIR}/toolchain-${view}.txt
       "compiler=${CMAKE_CXX_COMPILER_ID}\nversion=${CMAKE_CXX_COMPILER_VERSION}\npath=${CMAKE_CXX_COMPILER}\n"
       "target=${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}\narch=${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}\n"
       "processor=${CMAKE_SYSTEM_PROCESSOR}\nflags=${flags}\nfrida=${frida}\n")

  add_executable(${view} ${RUNNER} $<TARGET_OBJECTS:code_${view}>)
  replay_runner(${view} replay_generated_${view}.h replay_calibration_${view}.h)
endforeach()

# Replay's self-check: the implementation view's runner on Replay's own probe
# classes, which calibrate.py builds and runs with the facts it has just
# measured, before the view itself is built.
add_executable(selfcheck_implementation ${RUNNER} ${REPLAY_HOME}/selfcheck/selfcheck.cpp)
replay_runner(selfcheck_implementation selfcheck_generated.h replay_calibration_implementation.h)

# The implementation view, its calibration program and its self-check intercept through frida-gum.
foreach(target implementation selfcheck_implementation)
  target_sources(${target} PRIVATE ${REPLAY_HOME}/intercept.cpp)
endforeach()
foreach(target implementation calibrate_implementation selfcheck_implementation)
  target_compile_definitions(${target} PRIVATE REPLAY_INTERCEPT=1)
  target_include_directories(${target} PRIVATE ${FRIDA_DEVKIT})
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
endforeach()
