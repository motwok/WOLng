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
#include "platform/windows/api.hpp"

namespace wolng {

namespace {

class CngHmac final : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message) const override
    {
        auto& api = win_api();
        BCRYPT_ALG_HANDLE alg = nullptr;
        if (!BCRYPT_SUCCESS(
                api.BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) {
            throw CryptoError("BCryptOpenAlgorithmProvider");
        }
        Sha1Digest digest{};
        const NTSTATUS status = api.BCryptHash(alg, const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()),
                                               const_cast<PUCHAR>(message.data()), static_cast<ULONG>(message.size()),
                                               digest.data(), static_cast<ULONG>(digest.size()));
        api.BCryptCloseAlgorithmProvider(alg, 0);
        if (!BCRYPT_SUCCESS(status)) {
            throw CryptoError("BCryptHash");
        }
        return digest;
    }
};

} // namespace

const HmacSha1& system_hmac()
{
    static const CngHmac hmac;
    return hmac;
}

void system_random(std::span<std::uint8_t> out)
{
    if (!BCRYPT_SUCCESS(win_api().BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()),
                                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG))) {
        throw CryptoError("BCryptGenRandom");
    }
}

} // namespace wolng
