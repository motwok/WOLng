# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.28)

option(WOLNG_TESTS "Build the tests" OFF)
option(WOLNG_COVERAGE "Instrument for line coverage (GCC/Clang)" OFF)
option(WOLNG_TEST_HOOKS "Test build: host actions are logged instead of executed" OFF)

if(WOLNG_TESTS)
  list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()

project(WOLng LANGUAGES CXX)
if(WIN32)
  enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
# Shared runtime: wolngd, wolng_sdk and the modules pass C++ objects to each other (LOAD-5); the sender
# sets the static one.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Programs, wolng_sdk and the tests in one folder, so that Windows finds the DLL.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src")

include(cmake/Version.cmake)
include(cmake/Warnings.cmake)

set(WOLNG_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${WOLNG_GENERATED_DIR}")
configure_file(cmake/version.hpp.in "${WOLNG_GENERATED_DIR}/version.hpp" @ONLY)

add_subdirectory(src)

if(WOLNG_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

include(cmake/Packaging.cmake)
