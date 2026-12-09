cmake_minimum_required(VERSION 3.20)
project(replay_proof CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# frida-gum.lib is built against the static runtime (/MT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

foreach(config "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${CMAKE_SOURCE_DIR}/bin)
endforeach()

set(FRIDA_DEVKIT "" CACHE PATH "Directory of the unpacked frida-gum devkit")

# Production: the shipped program, fully optimised, nothing from Replay.
add_executable(production production_main.cpp stack.cpp)

# Implementation side: the recording driven straight into the real FixedArray.
add_executable(implementation implementation_harness.cpp replay_engine.cpp)

# Usage side: the unchanged Stack against a played-back or verified FixedArray,
# reached through frida-gum trampolines.  Inlining is off so header-defined
# functions keep one shared, hookable copy; debug info gives file and line.
add_executable(usage usage_driver.cpp stack.cpp replay_engine.cpp)
target_include_directories(usage PRIVATE ${FRIDA_DEVKIT})
if(MSVC)
  target_compile_options(usage PRIVATE /Ob0 /Zi)
  target_link_options(usage PRIVATE /DEBUG /INCREMENTAL:NO /OPT:NOICF)
  target_link_libraries(usage PRIVATE ${FRIDA_DEVKIT}/frida-gum.lib)
else()
  target_compile_options(usage PRIVATE -fno-inline -g)
  target_link_libraries(usage PRIVATE ${FRIDA_DEVKIT}/libfrida-gum.a)
  if(APPLE)
    target_link_libraries(usage PRIVATE resolv m dl)
    # macOS keeps debug info in the object files; collect it into usage.dSYM
    # so file and line can be found.
    add_custom_command(TARGET usage POST_BUILD COMMAND dsymutil $<TARGET_FILE:usage>)
  else()
    target_link_libraries(usage PRIVATE m resolv atomic dl rt pthread)
  endif()
endif()
