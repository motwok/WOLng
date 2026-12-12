# Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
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
