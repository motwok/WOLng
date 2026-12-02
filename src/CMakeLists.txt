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
