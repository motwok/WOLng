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
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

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
