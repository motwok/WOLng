// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// clang-format off
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
// clang-format on

namespace wolng {

// Windows functions used by the platform layer; tests replace entries to reach error paths.
struct WinApi {
    decltype(&::BCryptOpenAlgorithmProvider) BCryptOpenAlgorithmProvider = &::BCryptOpenAlgorithmProvider;
    decltype(&::BCryptCloseAlgorithmProvider) BCryptCloseAlgorithmProvider = &::BCryptCloseAlgorithmProvider;
    decltype(&::BCryptHash) BCryptHash = &::BCryptHash;
    decltype(&::BCryptGenRandom) BCryptGenRandom = &::BCryptGenRandom;
};

WinApi& win_api();

} // namespace wolng
