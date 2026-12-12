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

find_package(GTest CONFIG REQUIRED)

set(WOLNG_UNIT_TESTS
  unit/test_base32.cpp
  unit/test_config.cpp
  unit/test_cmdmod.cpp
  unit/test_crypto.cpp
  unit/test_compose.cpp
  unit/test_docker.cpp
  unit/test_hyperv.cpp
  unit/test_hyperv_vm.cpp
  unit/test_ini.cpp
  unit/test_keys.cpp
  unit/test_libvirt.cpp
  unit/test_log.cpp
  unit/test_machines.cpp
  unit/test_mac.cpp
  unit/test_module_loading.cpp
  unit/test_message.cpp
  unit/test_multiplex.cpp
  unit/test_net.cpp
  unit/test_otp.cpp
  unit/test_packet.cpp
  unit/test_profile.cpp
  unit/test_portainer.cpp
  unit/test_posix.cpp
  unit/test_rate_limit.cpp
  unit/test_replay.cpp
  unit/test_router.cpp
  unit/test_host_module.cpp
  unit/test_receiver.cpp
  unit/test_relay.cpp
  unit/test_sender.cpp
  unit/test_service_cli.cpp
  unit/test_text.cpp
  unit/test_verify.cpp
  unit/test_windows.cpp)

set(WOLNG_TESTED_LIBS
    wolng_modules,wolng_mod_host,wolng_mod_relay,wolng_mod_multiplex,wolng_mod_command,wolng_mod_docker_container,wolng_mod_docker_compose,wolng_mod_docker_portainer,wolng_docker_common,wolng_mod_hyperv,wolng_sender_sdk,wolng_service)
if(TARGET wolng_mod_libvirt)
  set(WOLNG_TESTED_LIBS wolng_mod_libvirt,${WOLNG_TESTED_LIBS})
endif()

add_executable(wolng_tests ${WOLNG_UNIT_TESTS})
# Whole archives: every source file is in the test binary, so unused code shows up as uncovered.
target_link_libraries(wolng_tests PRIVATE
  "$<LINK_LIBRARY:WHOLE_ARCHIVE,${WOLNG_TESTED_LIBS}>"
  wolng_sdk GTest::gtest GTest::gtest_main)
if(WIN32)
  target_link_libraries(wolng_tests PRIVATE wolng_messages)
endif()

# Module binaries for the tests of the loaders (LOAD-6): one with an entry, one without.
add_library(wolng-test MODULE module/test_module.cpp)
target_link_libraries(wolng-test PRIVATE wolng_sdk)
wolng_target_settings(wolng-test)
add_library(wolng-test-noentry MODULE module/test_module.cpp)
target_link_libraries(wolng-test-noentry PRIVATE wolng_sdk)
target_compile_definitions(wolng-test-noentry PRIVATE WOLNG_TEST_NO_ENTRY)
wolng_target_settings(wolng-test-noentry)
add_dependencies(wolng_tests wolng-test wolng-test-noentry)
target_include_directories(wolng_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(wolng_tests PRIVATE WOLNG_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors"
                                              WOLNG_TEST_MODULE="$<TARGET_FILE:wolng-test>"
                                              WOLNG_TEST_MODULE_NOENTRY="$<TARGET_FILE:wolng-test-noentry>"
                                              WOLNG_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
wolng_target_settings(wolng_tests)
add_test(NAME wolng_tests COMMAND wolng_tests)

add_executable(wolng_integration_tests integration/test_integration.cpp)
target_link_libraries(wolng_integration_tests PRIVATE wolng_sdk GTest::gtest GTest::gtest_main)
target_compile_definitions(wolng_integration_tests PRIVATE WOLNG_BIN_DIR="$<TARGET_FILE_DIR:wolng>"
                                                         WOLNG_MODULE_DIR="$<TARGET_FILE_DIR:wolng>/modules"
                                                         WOLNG_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_dependencies(wolng_integration_tests wolng wolngd)
wolng_target_settings(wolng_integration_tests)
add_test(NAME wolng_integration_tests COMMAND wolng_integration_tests)
