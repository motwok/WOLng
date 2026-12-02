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
  core/rate_limit.cpp
  core/secret.cpp
  core/text.cpp
  core/verify.cpp
  "${WOLNG_GENERATED_DIR}/messages_en.inc")
target_include_directories(wolng_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${WOLNG_GENERATED_DIR}")
wolng_target_settings(wolng_core)

if(WIN32)
  add_library(wolng_platform STATIC
    platform/windows/api.cpp
    platform/windows/crypto_windows.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core bcrypt ws2_32 iphlpapi)
elseif(APPLE)
  add_library(wolng_platform STATIC
    platform/macos/api.cpp
    platform/macos/crypto_macos.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core)
else()
  find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
  add_library(wolng_platform STATIC
    platform/linux/api.cpp
    platform/linux/crypto_linux.cpp)
  target_link_libraries(wolng_platform PUBLIC wolng_core OpenSSL::Crypto)
endif()
wolng_target_settings(wolng_platform)
