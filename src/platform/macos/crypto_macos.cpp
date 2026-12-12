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
#include "platform/macos/api.hpp"

namespace wolng {

namespace {

class CommonCryptoHmac final : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message) const override
    {
        Sha1Digest digest{};
        CCHmac(kCCHmacAlgSHA1, key.data(), key.size(), message.data(), message.size(), digest.data());
        return digest;
    }
};

} // namespace

const HmacSha1& system_hmac()
{
    static const CommonCryptoHmac hmac;
    return hmac;
}

void system_random(std::span<std::uint8_t> out)
{
    if (mac_api().SecRandomCopyBytes(kSecRandomDefault, out.size(), out.data()) != errSecSuccess) {
        throw CryptoError("SecRandomCopyBytes");
    }
}

} // namespace wolng
