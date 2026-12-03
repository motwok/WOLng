// SPDX-License-Identifier: AGPL-3.0-or-later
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
