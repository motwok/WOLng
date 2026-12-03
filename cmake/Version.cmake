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
