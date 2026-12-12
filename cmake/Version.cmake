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

# WOLNG_VERSION: set by CI; otherwise git describe; otherwise 0.0.0-dev.
if(NOT WOLNG_VERSION)
  find_package(Git QUIET)
  if(GIT_FOUND)
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" describe --tags --always
      WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
      OUTPUT_VARIABLE _wolng_describe
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
      RESULT_VARIABLE _wolng_describe_result)
    if(_wolng_describe_result EQUAL 0 AND _wolng_describe)
      string(REGEX REPLACE "^v" "" WOLNG_VERSION "${_wolng_describe}")
    endif()
  endif()
endif()
if(NOT WOLNG_VERSION)
  set(WOLNG_VERSION "0.0.0-dev")
endif()
message(STATUS "WOLng version: ${WOLNG_VERSION}")
