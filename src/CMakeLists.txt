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

add_library(wolng_service STATIC
  service/cli.cpp
  service/daemon.cpp
  service/receiver.cpp)
target_link_libraries(wolng_service PUBLIC wolng_platform)
wolng_target_settings(wolng_service)

add_library(wolng_sender STATIC
  sender/main_sender.cpp
  sender/sender.cpp)
target_link_libraries(wolng_sender PUBLIC wolng_service)
wolng_target_settings(wolng_sender)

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
wolng_program(wolng-hostd wolng_service)

add_library(wolng_relay STATIC relay/relay.cpp)
target_link_libraries(wolng_relay PUBLIC wolng_service)
wolng_target_settings(wolng_relay)
wolng_program(wolng-relay wolng_relay)

find_package(nlohmann_json CONFIG REQUIRED)
if(WIN32)
  set(WOLNG_MACHINES_OS docker/transport_windows.cpp hyperv/wmi_windows.cpp)
else()
  set(WOLNG_MACHINES_OS docker/transport_posix.cpp)
endif()
add_library(wolng_machines STATIC
  cmdmod/command_platform.cpp
  docker/docker_backend.cpp
  docker/http.cpp
  ${WOLNG_MACHINES_OS}
  hyperv/hyperv_backend.cpp
  machines/machines.cpp
  machines/platforms.cpp)
target_link_libraries(wolng_machines PUBLIC wolng_service nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(wolng_machines PUBLIC wbemuuid oleaut32)
endif()
wolng_target_settings(wolng_machines)

if(NOT WIN32 AND NOT APPLE)
  find_path(LIBVIRT_INCLUDE_DIR libvirt/libvirt.h REQUIRED)
  add_library(wolng_libvirt STATIC libvirt/libvirt_api.cpp libvirt/libvirt_backend.cpp)
  target_include_directories(wolng_libvirt PUBLIC "${LIBVIRT_INCLUDE_DIR}")
  target_link_libraries(wolng_libvirt PUBLIC wolng_machines ${CMAKE_DL_LIBS})
  wolng_target_settings(wolng_libvirt)
  wolng_program(wolng-vmd wolng_libvirt)
elseif(APPLE)
  wolng_program(wolng-vmd wolng_machines)
endif()
if(WIN32)
  wolng_program(wolng-hyperv wolng_machines)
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
