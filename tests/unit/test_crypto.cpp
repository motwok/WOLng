/*
 * Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "platform/crypto.hpp"

#include <gtest/gtest.h>

#include <array>

using namespace wolng;

TEST(Crypto, RandomFills)
{
    std::array<std::uint8_t, 32> a{};
    std::array<std::uint8_t, 32> b{};
    system_random(a);
    system_random(b);
    EXPECT_NE(a, b);
}

#if defined(_WIN32)
#include "platform/windows/api.hpp"

TEST(Crypto, WindowsFailures)
{
    auto& api = win_api();
    const auto saved = api;
    const std::array<std::uint8_t, 1> one{1};

    api.BCryptOpenAlgorithmProvider = [](BCRYPT_ALG_HANDLE*, LPCWSTR, LPCWSTR, ULONG) -> NTSTATUS {
        return static_cast<NTSTATUS>(0xC0000001L);
    };
    EXPECT_THROW(system_hmac().compute(one, one), CryptoError);
    api = saved;

    api.BCryptHash = [](BCRYPT_ALG_HANDLE, PUCHAR, ULONG, PUCHAR, ULONG, PUCHAR, ULONG) -> NTSTATUS {
        return static_cast<NTSTATUS>(0xC0000001L);
    };
    EXPECT_THROW(system_hmac().compute(one, one), CryptoError);
    api = saved;

    api.BCryptGenRandom = [](BCRYPT_ALG_HANDLE, PUCHAR, ULONG, ULONG) -> NTSTATUS {
        return static_cast<NTSTATUS>(0xC0000001L);
    };
    std::array<std::uint8_t, 4> buf{};
    EXPECT_THROW(system_random(buf), CryptoError);
    api = saved;
}
#elif defined(__linux__)
#include "platform/linux/api.hpp"

#include <cerrno>

TEST(Crypto, LinuxFailures)
{
    auto& api = linux_api();
    const auto saved = api;
    const std::array<std::uint8_t, 1> one{1};

    api.EVP_MAC_fetch = [](OSSL_LIB_CTX*, const char*, const char*) -> EVP_MAC* { return nullptr; };
    EXPECT_THROW(system_hmac().compute(one, one), CryptoError);
    api = saved;

    api.EVP_MAC_CTX_new = [](EVP_MAC*) -> EVP_MAC_CTX* { return nullptr; };
    EXPECT_THROW(system_hmac().compute(one, one), CryptoError);
    api = saved;

    api.EVP_MAC_final = [](EVP_MAC_CTX*, unsigned char*, size_t*, size_t) -> int { return 0; };
    EXPECT_THROW(system_hmac().compute(one, one), CryptoError);
    api = saved;

    static int calls = 0;
    calls = 0;
    api.getrandom = [](void* buf, size_t len, unsigned int flags) -> ssize_t {
        if (++calls == 1) {
            errno = EINTR;
            return -1;
        }
        if (calls == 2) {
            return ::getrandom(buf, len > 1 ? 1 : len, flags);
        }
        errno = EIO;
        return -1;
    };
    std::array<std::uint8_t, 4> buf{};
    EXPECT_THROW(system_random(buf), CryptoError);
    EXPECT_EQ(calls, 3);
    api = saved;
}
#elif defined(__APPLE__)
#include "platform/macos/api.hpp"

TEST(Crypto, MacFailures)
{
    auto& api = mac_api();
    const auto saved = api;
    api.SecRandomCopyBytes = [](SecRandomRef, size_t, void*) { return -1; };
    std::array<std::uint8_t, 4> buf{};
    EXPECT_THROW(system_random(buf), CryptoError);
    api = saved;
}
#endif
