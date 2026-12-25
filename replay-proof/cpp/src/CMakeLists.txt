cmake_minimum_required(VERSION 3.20)
project(replay_proof CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# frida-gum.lib is built against the static runtime (/MT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(REPLAY_HOME "" CACHE PATH "Replay's C++ files")
set(FRIDA_DEVKIT "" CACHE PATH "Directory of the unpacked frida-gum devkit")
set(API_FILE "stack.h" CACHE STRING "The surface's header, for the runner's API_FILE")
set(GENERATED_DIR "" CACHE PATH "Where build.py writes the headers generated from the recording")

foreach(config "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${CMAKE_SOURCE_DIR}/bin)
endforeach()

set(CODE fixed_array.cpp stack.cpp connection.cpp ticket.cpp pool.cpp client.cpp keeper.cpp meter.cpp gauge.cpp depot.cpp borrower.cpp)
# Both views are built without optimisation or inlining: the implementation
# view so that every call can be hooked, and both so that a skeleton's call
# to replay_not_implemented() isn't a tail call, which would hide the
# function that raised the signal.
if(MSVC)
  set(NO_OPT /Od /Ob0)
else()
  set(NO_OPT -O0 -fno-inline)
endif()

# Production: the shipped program, optimised, with nothing from Replay.
add_executable(production production_main.cpp ${CODE})
target_include_directories(production PRIVATE ${REPLAY_HOME})

foreach(view surface implementation)
  # The code under test on its own first, so that its own errors are INCOMPLETE.
  add_library(code_${view} OBJECT ${CODE})
  target_include_directories(code_${view} PRIVATE ${REPLAY_HOME})
  target_compile_options(code_${view} PRIVATE ${NO_OPT})

  # The recording's init.file on its own too, written by build.py.
  add_library(init_${view} OBJECT ${GENERATED_DIR}/init_check.cpp)
  target_include_directories(init_${view} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR})

  add_executable(${view} ${REPLAY_HOME}/runner.cpp ${REPLAY_HOME}/engine.cpp ${REPLAY_HOME}/symbols.cpp
                 $<TARGET_OBJECTS:code_${view}>)
  target_include_directories(${view} PRIVATE ${REPLAY_HOME} ${CMAKE_SOURCE_DIR} ${GENERATED_DIR})
  target_compile_definitions(${view} PRIVATE "API_FILE=\"${API_FILE}\""
                                             "REPLAY_GENERATED=\"replay_generated_${view}.h\"")
  target_compile_options(${view} PRIVATE ${NO_OPT})
  if(MSVC)
    target_compile_options(${view} PRIVATE /Zi)
    target_link_options(${view} PRIVATE /DEBUG /INCREMENTAL:NO /OPT:NOREF /OPT:NOICF)
    target_link_libraries(${view} PRIVATE dbghelp)
  elseif(NOT APPLE)
    target_link_options(${view} PRIVATE -rdynamic)  # dladdr() names the executable's functions
    target_link_libraries(${view} PRIVATE dl)
  endif()
endforeach()

# The implementation view intercepts through frida-gum.
target_sources(implementation PRIVATE ${REPLAY_HOME}/intercept.cpp)
target_compile_definitions(implementation PRIVATE REPLAY_INTERCEPT=1)
target_include_directories(implementation PRIVATE ${FRIDA_DEVKIT})
if(MSVC)
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/frida-gum.lib)
elseif(APPLE)
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a resolv m dl)
else()
  target_link_libraries(implementation PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a m resolv atomic dl rt pthread)
endif()
