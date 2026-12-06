cmake_minimum_required(VERSION 3.24)

project(Beatbox VERSION 0.1.0 LANGUAGES C CXX)

option(BEATBOX_BUILD_PLUGIN "Build the JUCE plugin" ON)
option(BEATBOX_BUILD_TESTS "Build the tests" ON)
option(BEATBOX_BUILD_TOOLS "Build the tools" ON)
option(BEATBOX_WARNINGS_AS_ERRORS "Treat warnings in core, tests and tools as errors" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()
if(MSVC)
    # Static runtime: the plugin must not depend on the host having the matching VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(cmake/dependencies.cmake)

add_library(beatbox_warnings INTERFACE)
if(MSVC)
    target_compile_options(beatbox_warnings INTERFACE /W4 /permissive- /utf-8)
else()
    target_compile_options(beatbox_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
endif()
if(BEATBOX_WARNINGS_AS_ERRORS)
    target_compile_options(beatbox_warnings INTERFACE $<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>)
endif()

add_subdirectory(core)

if(BEATBOX_BUILD_PLUGIN)
    add_subdirectory(plugin)
endif()

if(BEATBOX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(BEATBOX_BUILD_TOOLS)
    add_subdirectory(tools)
endif()
