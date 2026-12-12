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

add_custom_command(
  OUTPUT "${WOLNG_GENERATED_DIR}/messages_en.inc"
  COMMAND "${CMAKE_COMMAND}" -DPO=${PROJECT_SOURCE_DIR}/l10n/en-US.po -DOUT=${WOLNG_GENERATED_DIR}/messages_en.inc
          -P "${PROJECT_SOURCE_DIR}/cmake/GenMessages.cmake"
  DEPENDS "${PROJECT_SOURCE_DIR}/l10n/en-US.po" "${PROJECT_SOURCE_DIR}/cmake/GenMessages.cmake"
  COMMENT "Generating compiled-in en-US messages")

set(WOLNG_CORE_SOURCES
  core/base32.cpp
  core/config.cpp
  core/ini.cpp
  core/keys.cpp
  core/log.cpp
  core/mac.cpp
  core/message.cpp
  core/net.cpp
  core/otp.cpp
  core/packet.cpp
  core/profile.cpp
  core/rate_limit.cpp
  core/replay.cpp
  core/secret.cpp
  core/text.cpp
  core/verify.cpp
  "${WOLNG_GENERATED_DIR}/messages_en.inc")

if(WIN32)
  # Message table of all catalogs, embedded in every program (L10N-2, E-82).
  get_filename_component(WOLNG_RC_DIR "${CMAKE_RC_COMPILER}" DIRECTORY)
  find_program(WOLNG_MC mc HINTS "${WOLNG_RC_DIR}" REQUIRED)
  file(GLOB WOLNG_CATALOGS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/l10n/*.po")
  add_custom_command(
    OUTPUT "${WOLNG_GENERATED_DIR}/wolng_messages.rc"
    COMMAND "${CMAKE_COMMAND}" -DLOG=${CMAKE_CURRENT_SOURCE_DIR}/core/log.cpp -DL10N=${PROJECT_SOURCE_DIR}/l10n
            -DOUT=${WOLNG_GENERATED_DIR}/wolng_messages.mc -P "${PROJECT_SOURCE_DIR}/cmake/GenMessageTable.cmake"
    COMMAND "${WOLNG_MC}" -h "${WOLNG_GENERATED_DIR}" -r "${WOLNG_GENERATED_DIR}"
            "${WOLNG_GENERATED_DIR}/wolng_messages.mc"
    DEPENDS ${WOLNG_CATALOGS} "${CMAKE_CURRENT_SOURCE_DIR}/core/log.cpp" "${PROJECT_SOURCE_DIR}/cmake/GenMessageTable.cmake"
    COMMENT "Generating the Windows message table")
  add_library(wolng_messages OBJECT "${WOLNG_GENERATED_DIR}/wolng_messages.rc")
  target_include_directories(wolng_messages PRIVATE "${WOLNG_GENERATED_DIR}")

  set(WOLNG_PLATFORM_SOURCES
    platform/common.cpp
    platform/host_hooks.cpp
    platform/windows/api.cpp
    platform/windows/crypto_windows.cpp
    platform/windows/host_windows.cpp
    platform/windows/loop_windows.cpp
    platform/windows/module_loader.cpp
    platform/windows/netmon_windows.cpp
    platform/windows/process_windows.cpp
    platform/windows/registry_store.cpp
    platform/windows/system_windows.cpp
    platform/windows/udp_windows.cpp)
  set(WOLNG_PLATFORM_LIBS bcrypt ws2_32 iphlpapi crypt32 shell32 ole32 advapi32)
elseif(APPLE)
  set(WOLNG_PLATFORM_SOURCES
    platform/common.cpp
    platform/host_hooks.cpp
    platform/posix/api.cpp
    platform/posix/console_posix.cpp
    platform/posix/file_store.cpp
    platform/posix/host_posix.cpp
    platform/posix/misc_posix.cpp
    platform/posix/module_loader.cpp
    platform/posix/process_posix.cpp
    platform/posix/udp_posix.cpp
    platform/macos/api.cpp
    platform/macos/crypto_macos.cpp
    platform/macos/host_macos.cpp
    platform/macos/loop_macos.cpp
    platform/macos/netmon_macos.cpp
    platform/macos/sockaddr_macos.cpp
    platform/macos/system_macos.cpp)
  set(WOLNG_PLATFORM_LIBS "-framework CoreFoundation" "-framework Security")
else()
  find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
  set(WOLNG_PLATFORM_SOURCES
    platform/common.cpp
    platform/host_hooks.cpp
    platform/posix/api.cpp
    platform/posix/console_posix.cpp
    platform/posix/file_store.cpp
    platform/posix/host_posix.cpp
    platform/posix/misc_posix.cpp
    platform/posix/module_loader.cpp
    platform/posix/process_posix.cpp
    platform/posix/udp_posix.cpp
    platform/linux/api.cpp
    platform/linux/crypto_linux.cpp
    platform/linux/loop_linux.cpp
    platform/linux/netmon_linux.cpp
    platform/linux/sockaddr_linux.cpp
    platform/linux/system_linux.cpp)
  set(WOLNG_PLATFORM_LIBS OpenSSL::Crypto ${CMAKE_DL_LIBS})
endif()

function(wolng_base_settings target)
  target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${WOLNG_GENERATED_DIR}")
  target_link_libraries(${target} PUBLIC ${WOLNG_PLATFORM_LIBS})
  if(APPLE)
    # IPV6_PKTINFO and IPV6_RECVPKTINFO.
    target_compile_definitions(${target} PUBLIC __APPLE_USE_RFC_3542)
  endif()
  wolng_target_settings(${target})
endfunction()

# Core and platform for the sender: no shared libraries, static runtime (BLD-3, E-91).
add_library(wolng_base STATIC ${WOLNG_CORE_SOURCES} ${WOLNG_PLATFORM_SOURCES})
wolng_base_settings(wolng_base)
set_target_properties(wolng_base PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Shared by wolngd and its modules: core, platform, module interface and helpers (LOAD-5).
add_library(wolng_sdk SHARED ${WOLNG_CORE_SOURCES} ${WOLNG_PLATFORM_SOURCES} sdk/machines.cpp sdk/module.cpp)
wolng_base_settings(wolng_sdk)
set_target_properties(wolng_sdk PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON INSTALL_NAME_DIR "@rpath")

add_library(wolng_service STATIC
  service/cli.cpp
  service/daemon.cpp
  service/module_loading.cpp
  service/receiver.cpp
  service/router.cpp)
target_link_libraries(wolng_service PUBLIC wolng_sdk)
wolng_target_settings(wolng_service)

set(WOLNG_SENDER_SOURCES sender/main_sender.cpp sender/sender.cpp)
add_library(wolng_sender STATIC ${WOLNG_SENDER_SOURCES})
target_link_libraries(wolng_sender PUBLIC wolng_base)
set_target_properties(wolng_sender PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
wolng_target_settings(wolng_sender)
if(WOLNG_TESTS)
  # The sender on the shared library, for the unit tests.
  add_library(wolng_sender_sdk STATIC ${WOLNG_SENDER_SOURCES})
  target_link_libraries(wolng_sender_sdk PUBLIC wolng_sdk)
  wolng_target_settings(wolng_sender_sdk)
endif()

# Module code as a static library: in wolngd or a module binary, and in the unit tests.
function(wolng_module name)
  add_library(${name} STATIC ${ARGN})
  target_link_libraries(${name} PUBLIC wolng_sdk)
  wolng_target_settings(${name})
endfunction()

# Module binary (LOAD-1): wolng-<name>.dll, libwolng-<name>.so or libwolng-<name>.dylib in src/modules.
set(WOLNG_MODULE_BINARIES "")
function(wolng_module_binary name dir library)
  add_library(wolng-${name} MODULE modules/${dir}/entry.cpp)
  target_link_libraries(wolng-${name} PRIVATE ${library})
  wolng_target_settings(wolng-${name})
  set_target_properties(wolng-${name} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src/modules")
  if(WIN32)
    set_target_properties(wolng-${name} PROPERTIES PREFIX "")
  else()
    set_target_properties(wolng-${name} PROPERTIES PREFIX "lib")
  endif()
  if(APPLE)
    set_target_properties(wolng-${name} PROPERTIES SUFFIX ".dylib" INSTALL_RPATH "@loader_path/..")
  elseif(NOT WIN32)
    set_target_properties(wolng-${name} PROPERTIES INSTALL_RPATH "$ORIGIN/..")
  endif()
  set(WOLNG_MODULE_BINARIES ${WOLNG_MODULE_BINARIES} wolng-${name} PARENT_SCOPE)
endfunction()

wolng_module(wolng_mod_host modules/host/host_module.cpp)
wolng_module(wolng_mod_command modules/command/command_platform.cpp)
wolng_module(wolng_mod_relay modules/relay/relay.cpp)
wolng_module_binary(relay relay wolng_mod_relay)
wolng_module(wolng_mod_multiplex modules/multiplex/multiplex.cpp)
wolng_module_binary(multiplex multiplex wolng_mod_multiplex)

find_package(nlohmann_json CONFIG REQUIRED)
if(WIN32)
  wolng_module(wolng_docker_common modules/docker-common/docker_backend.cpp modules/docker-common/docker_update.cpp
               modules/docker-common/http.cpp
               modules/docker-common/transport_windows.cpp)
else()
  wolng_module(wolng_docker_common modules/docker-common/docker_backend.cpp modules/docker-common/docker_update.cpp
               modules/docker-common/http.cpp
               modules/docker-common/transport_posix.cpp)
endif()
target_link_libraries(wolng_docker_common PUBLIC nlohmann_json::nlohmann_json)
wolng_module(wolng_mod_docker_container modules/docker-container/docker_container.cpp)
target_link_libraries(wolng_mod_docker_container PUBLIC wolng_docker_common)
wolng_module_binary(docker-container docker-container wolng_mod_docker_container)
wolng_module(wolng_mod_docker_compose modules/docker-compose/compose_backend.cpp modules/docker-compose/compose_cli.cpp
             modules/docker-compose/docker_compose.cpp)
target_link_libraries(wolng_mod_docker_compose PUBLIC wolng_docker_common)
wolng_module_binary(docker-compose docker-compose wolng_mod_docker_compose)
find_package(CURL REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)
wolng_module(wolng_mod_docker_portainer modules/docker-portainer/curl_transport.cpp
             modules/docker-portainer/docker_portainer.cpp modules/docker-portainer/portainer_backend.cpp)
target_link_libraries(wolng_mod_docker_portainer PUBLIC CURL::libcurl yaml-cpp::yaml-cpp nlohmann_json::nlohmann_json)
wolng_module_binary(docker-portainer docker-portainer wolng_mod_docker_portainer)

if(WIN32)
  wolng_module(wolng_mod_hyperv modules/hyperv/hyperv_backend.cpp modules/hyperv/wmi_windows.cpp)
  target_link_libraries(wolng_mod_hyperv PUBLIC wbemuuid oleaut32)
  wolng_module_binary(hyperv hyperv wolng_mod_hyperv)
else()
  # The backend is tested with a fake WMI on every OS.
  wolng_module(wolng_mod_hyperv modules/hyperv/hyperv_backend.cpp)
endif()

if(NOT WIN32 AND NOT APPLE)
  find_path(LIBVIRT_INCLUDE_DIR libvirt/libvirt.h REQUIRED)
  wolng_module(wolng_mod_libvirt modules/libvirt/libvirt_api.cpp modules/libvirt/libvirt_backend.cpp)
  target_include_directories(wolng_mod_libvirt PUBLIC "${LIBVIRT_INCLUDE_DIR}")
  target_link_libraries(wolng_mod_libvirt PUBLIC ${CMAKE_DL_LIBS})
  wolng_module_binary(libvirt libvirt wolng_mod_libvirt)
endif()
set(WOLNG_MODULE_BINARIES ${WOLNG_MODULE_BINARIES} PARENT_SCOPE)

add_library(wolng_modules STATIC modules/builtin.cpp)
target_link_libraries(wolng_modules PUBLIC wolng_service wolng_mod_host wolng_mod_command)
wolng_target_settings(wolng_modules)

function(wolng_program name library)
  add_executable(${name} apps/${name}/main.cpp)
  target_link_libraries(${name} PRIVATE ${library})
  if(WIN32)
    target_link_libraries(${name} PRIVATE wolng_messages)
  endif()
  wolng_target_settings(${name})
endfunction()

wolng_program(wolng wolng_sender)
set_target_properties(wolng PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT WIN32 AND NOT APPLE AND NOT WOLNG_COVERAGE)
  # The sender has no shared libraries of its own (E-91).
  target_link_options(wolng PRIVATE -static-libstdc++ -static-libgcc)
endif()
wolng_program(wolngd wolng_modules)
if(APPLE)
  set_target_properties(wolngd PROPERTIES INSTALL_RPATH "@executable_path/../lib/wolng")
elseif(NOT WIN32)
  set_target_properties(wolngd PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/wolng")
endif()
add_dependencies(wolngd ${WOLNG_MODULE_BINARIES})

if(MSVC AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
  # The C++ runtime next to wolngd.exe, installed by the MSI (LOAD-5).
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
  include(InstallRequiredSystemLibraries)
  add_custom_command(TARGET wolngd POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                     ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} "$<TARGET_FILE_DIR:wolngd>")
endif()

# Catalogs besides the message table compiled into the programs (L10N-2): gettext on Linux, a bundle on macOS.
file(GLOB WOLNG_PO CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/l10n/*.po")
set(WOLNG_LOCALE_OUTPUTS "")
if(APPLE)
  set(WOLNG_BUNDLE "${CMAKE_BINARY_DIR}/WOLng.bundle")
  configure_file("${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist" "${WOLNG_BUNDLE}/Contents/Info.plist" COPYONLY)
  foreach(po IN LISTS WOLNG_PO)
    get_filename_component(tag "${po}" NAME_WE)
    string(REGEX REPLACE "-.*$" "" lang "${tag}")
    set(strings "${WOLNG_BUNDLE}/Contents/Resources/${lang}.lproj/Localizable.strings")
    add_custom_command(
      OUTPUT "${strings}"
      COMMAND "${CMAKE_COMMAND}" -DPO=${po} -DOUT=${strings} -P "${PROJECT_SOURCE_DIR}/cmake/GenStrings.cmake"
      DEPENDS "${po}" "${PROJECT_SOURCE_DIR}/cmake/GenStrings.cmake")
    list(APPEND WOLNG_LOCALE_OUTPUTS "${strings}")
  endforeach()
elseif(NOT WIN32)
  find_program(WOLNG_MSGFMT msgfmt REQUIRED)
  foreach(po IN LISTS WOLNG_PO)
    get_filename_component(tag "${po}" NAME_WE)
    if(NOT tag STREQUAL "en-US")
      # Language only (de), so that every de_* locale finds it.
      string(REGEX REPLACE "-.*$" "" lang "${tag}")
      set(mo "${CMAKE_BINARY_DIR}/locale/${lang}/LC_MESSAGES/wolng.mo")
      add_custom_command(
        OUTPUT "${mo}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/locale/${lang}/LC_MESSAGES"
        COMMAND "${WOLNG_MSGFMT}" -o "${mo}" "${po}"
        DEPENDS "${po}")
      list(APPEND WOLNG_LOCALE_OUTPUTS "${mo}")
    endif()
  endforeach()
endif()
if(WOLNG_LOCALE_OUTPUTS)
  add_custom_target(wolng_locale ALL DEPENDS ${WOLNG_LOCALE_OUTPUTS})
endif()
