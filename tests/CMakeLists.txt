# SPDX-License-Identifier: AGPL-3.0-or-later
find_package(GTest CONFIG REQUIRED)

set(WOLNG_UNIT_TESTS
  unit/test_base32.cpp
  unit/test_config.cpp
  unit/test_crypto.cpp
  unit/test_ini.cpp
  unit/test_keys.cpp
  unit/test_log.cpp
  unit/test_mac.cpp
  unit/test_message.cpp
  unit/test_net.cpp
  unit/test_otp.cpp
  unit/test_packet.cpp
  unit/test_rate_limit.cpp
  unit/test_text.cpp
  unit/test_verify.cpp)

add_executable(wolng_tests ${WOLNG_UNIT_TESTS})
target_link_libraries(wolng_tests PRIVATE wolng_platform wolng_core GTest::gtest GTest::gtest_main)
target_include_directories(wolng_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(wolng_tests PRIVATE WOLNG_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
wolng_target_settings(wolng_tests)
add_test(NAME wolng_tests COMMAND wolng_tests)
