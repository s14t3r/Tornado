cmake_minimum_required(VERSION 3.21)
project(TornadoPhysics LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR MSVC_CXX_ARCHITECTURE_ID MATCHES "ARM")
  message(FATAL_ERROR "Use the x64 Native Tools Command Prompt for Visual Studio.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(VICEHOOK_SDK "$ENV{VICEHOOK_SDK}" CACHE PATH "ViceHook SDK directory")
file(TO_CMAKE_PATH "${VICEHOOK_SDK}" VICEHOOK_SDK)
include(CTest)

set(sdk_files inc/natives.h lib/ViceHook.lib)
if(BUILD_TESTING)
  list(APPEND sdk_files sim/CMakeLists.txt)
endif()
foreach(file IN LISTS sdk_files)
  if(NOT EXISTS "${VICEHOOK_SDK}/${file}")
    message(FATAL_ERROR
      "Missing ${file}. Set VICEHOOK_SDK or pass -DVICEHOOK_SDK=<path> "
      "to the extracted ViceHook SDK directory.")
  endif()
endforeach()

function(configure_plugin_target target)
  target_include_directories(${target} PRIVATE "${VICEHOOK_SDK}/inc")
  target_link_libraries(${target} PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib")
  target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(${target} PRIVATE /W4 /WX /utf-8)
endfunction()

add_library(TornadoPhysics SHARED physics.cpp)
configure_plugin_target(TornadoPhysics)
set_target_properties(TornadoPhysics PROPERTIES SUFFIX ".asi")

if(BUILD_TESTING)
  add_subdirectory("${VICEHOOK_SDK}/sim" vhsim-build)
  add_executable(PhysicsProtocolTest protocol_test.cpp)
  configure_plugin_target(PhysicsProtocolTest)
  # The simulator's ViceHook.dll must sit beside the test executable.
  add_dependencies(PhysicsProtocolTest vhsim_vicehook)
  set_target_properties(PhysicsProtocolTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/vhsim$<0:>")
  add_test(NAME PhysicsProtocolTest COMMAND PhysicsProtocolTest)
endif()

install(TARGETS TornadoPhysics RUNTIME DESTINATION mods)
install(FILES main.lua manifest.ini DESTINATION mods/scripts/tornado)
