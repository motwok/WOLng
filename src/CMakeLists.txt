# SPDX-License-Identifier: AGPL-3.0-or-later
add_custom_command(
  OUTPUT "${WOLNG_GENERATED_DIR}/messages_en.inc"
  COMMAND "${CMAKE_COMMAND}" -DPO=${PROJECT_SOURCE_DIR}/l10n/en-US.po -DOUT=${WOLNG_GENERATED_DIR}/messages_en.inc
          -P "${PROJECT_SOURCE_DIR}/cmake/GenMessages.cmake"
  DEPENDS "${PROJECT_SOURCE_DIR}/l10n/en-US.po" "${PROJECT_SOURCE_DIR}/cmake/GenMessages.cmake"
  COMMENT "Generating compiled-in en-US messages")

add_library(wolng_core STATIC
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
target_include_directories(wolng_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${WOLNG_GENERATED_DIR}")
wolng_target_settings(wolng_core)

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
endif()

if(WIN32)
  add_library(wolng_platform STATIC
    platform/common.cpp
    platform/host_hooks.cpp
    platform/windows/api.cpp
    platform/windows/crypto_windows.cpp
    platform/windows/host_windows.cpp
    platform/windows/loop_windows.cpp
    platform/windows/netmon_windows.cpp
    platform/windows/process_windows.cpp
    platform/windows/registry_store.cpp
    platform/windows/system_windows.cpp
    platform/windows/udp_windows.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core bcrypt ws2_32 iphlpapi crypt32 shell32 ole32 advapi32)
elseif(APPLE)
  add_library(wolng_platform STATIC
    platform/common.cpp
    platform/host_hooks.cpp
    platform/posix/api.cpp
    platform/posix/console_posix.cpp
    platform/posix/file_store.cpp
    platform/posix/host_posix.cpp
    platform/posix/misc_posix.cpp
    platform/posix/process_posix.cpp
    platform/posix/udp_posix.cpp
    platform/macos/api.cpp
    platform/macos/crypto_macos.cpp
    platform/macos/host_macos.cpp
    platform/macos/loop_macos.cpp
    platform/macos/netmon_macos.cpp
    platform/macos/sockaddr_macos.cpp
    platform/macos/system_macos.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core "-framework CoreFoundation" "-framework Security")
  # IPV6_PKTINFO and IPV6_RECVPKTINFO.
  target_compile_definitions(wolng_platform PUBLIC __APPLE_USE_RFC_3542)
else()
  find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
  add_library(wolng_platform STATIC
    platform/common.cpp
    platform/host_hooks.cpp
    platform/posix/api.cpp
    platform/posix/console_posix.cpp
    platform/posix/file_store.cpp
    platform/posix/host_posix.cpp
    platform/posix/misc_posix.cpp
    platform/posix/process_posix.cpp
    platform/posix/udp_posix.cpp
    platform/linux/api.cpp
    platform/linux/crypto_linux.cpp
    platform/linux/loop_linux.cpp
    platform/linux/netmon_linux.cpp
    platform/linux/sockaddr_linux.cpp
    platform/linux/system_linux.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core OpenSSL::Crypto)
endif()
wolng_target_settings(wolng_platform)

# Module interface and helpers (BLD-4).
add_library(wolng_sdk STATIC
  sdk/machines.cpp
  sdk/module.cpp)
target_link_libraries(wolng_sdk PUBLIC wolng_platform)
wolng_target_settings(wolng_sdk)

add_library(wolng_service STATIC
  service/cli.cpp
  service/daemon.cpp
  service/receiver.cpp
  service/router.cpp)
target_link_libraries(wolng_service PUBLIC wolng_sdk)
wolng_target_settings(wolng_service)

add_library(wolng_sender STATIC
  sender/main_sender.cpp
  sender/sender.cpp)
target_link_libraries(wolng_sender PUBLIC wolng_service)
wolng_target_settings(wolng_sender)

function(wolng_module name)
  add_library(${name} STATIC ${ARGN})
  target_link_libraries(${name} PUBLIC wolng_sdk)
  wolng_target_settings(${name})
endfunction()

wolng_module(wolng_mod_host modules/host/host_module.cpp)
wolng_module(wolng_mod_relay modules/relay/relay.cpp)
wolng_module(wolng_mod_command modules/command/command_platform.cpp)

find_package(nlohmann_json CONFIG REQUIRED)
if(WIN32)
  wolng_module(wolng_docker_common modules/docker-common/docker_backend.cpp modules/docker-common/http.cpp
               modules/docker-common/transport_windows.cpp)
else()
  wolng_module(wolng_docker_common modules/docker-common/docker_backend.cpp modules/docker-common/http.cpp
               modules/docker-common/transport_posix.cpp)
endif()
target_link_libraries(wolng_docker_common PUBLIC nlohmann_json::nlohmann_json)
wolng_module(wolng_mod_docker_container modules/docker-container/docker_container.cpp)
target_link_libraries(wolng_mod_docker_container PUBLIC wolng_docker_common)
wolng_module(wolng_mod_docker_compose modules/docker-compose/docker_compose.cpp)
target_link_libraries(wolng_mod_docker_compose PUBLIC wolng_docker_common)

if(WIN32)
  wolng_module(wolng_mod_hyperv modules/hyperv/hyperv_backend.cpp modules/hyperv/wmi_windows.cpp)
  target_link_libraries(wolng_mod_hyperv PUBLIC wbemuuid oleaut32)
else()
  # The backend is tested with a fake WMI on every OS.
  wolng_module(wolng_mod_hyperv modules/hyperv/hyperv_backend.cpp)
endif()

set(WOLNG_BUILTIN wolng_mod_host wolng_mod_relay wolng_mod_command wolng_mod_docker_container
    wolng_mod_docker_compose)
if(WIN32)
  list(APPEND WOLNG_BUILTIN wolng_mod_hyperv)
elseif(NOT APPLE)
  find_path(LIBVIRT_INCLUDE_DIR libvirt/libvirt.h REQUIRED)
  wolng_module(wolng_mod_libvirt modules/libvirt/libvirt_api.cpp modules/libvirt/libvirt_backend.cpp)
  target_include_directories(wolng_mod_libvirt PUBLIC "${LIBVIRT_INCLUDE_DIR}")
  target_link_libraries(wolng_mod_libvirt PUBLIC ${CMAKE_DL_LIBS})
  list(APPEND WOLNG_BUILTIN wolng_mod_libvirt)
endif()

add_library(wolng_modules STATIC modules/builtin.cpp)
target_link_libraries(wolng_modules PUBLIC wolng_service ${WOLNG_BUILTIN})
wolng_target_settings(wolng_modules)

function(wolng_program name library)
  add_executable(${name} apps/${name}/main.cpp)
  target_link_libraries(${name} PRIVATE ${library})
  if(WIN32)
    target_link_libraries(${name} PRIVATE wolng_messages)
  endif()
  wolng_target_settings(${name})
  if(NOT WIN32 AND NOT APPLE AND NOT WOLNG_COVERAGE)
    target_link_options(${name} PRIVATE -static-libstdc++ -static-libgcc)
  endif()
endfunction()

wolng_program(wolng wolng_sender)
wolng_program(wolngd wolng_modules)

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
