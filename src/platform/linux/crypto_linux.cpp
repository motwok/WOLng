// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/crypto.hpp"
#include "platform/linux/api.hpp"

#include <openssl/core_names.h>
#include <openssl/evp.h>

#include <cerrno>

namespace wolng {

namespace {

class OpenSslHmac final : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message) const override
    {
        auto& api = linux_api();
        EVP_MAC* mac = api.EVP_MAC_fetch(nullptr, "HMAC", nullptr);
        if (mac == nullptr) {
            throw CryptoError("EVP_MAC_fetch");
        }
        EVP_MAC_CTX* ctx = api.EVP_MAC_CTX_new(mac);
        api.EVP_MAC_free(mac);
        if (ctx == nullptr) {
            throw CryptoError("EVP_MAC_CTX_new");
        }
        char digest_name[] = "SHA1";
        const OSSL_PARAM params[] = {
            OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, digest_name, 0),
            OSSL_PARAM_construct_end(),
        };
        Sha1Digest digest{};
        std::size_t length = 0;
        const bool ok = api.EVP_MAC_init(ctx, key.data(), key.size(), params) == 1 &&
                        api.EVP_MAC_update(ctx, message.data(), message.size()) == 1 &&
                        api.EVP_MAC_final(ctx, digest.data(), &length, digest.size()) == 1 && length == digest.size();
        api.EVP_MAC_CTX_free(ctx);
        if (!ok) {
            throw CryptoError("EVP_MAC");
        }
        return digest;
    }
};

} // namespace

const HmacSha1& system_hmac()
{
    static const OpenSslHmac hmac;
    return hmac;
}

void system_random(std::span<std::uint8_t> out)
{
    std::size_t done = 0;
    while (done < out.size()) {
        const auto n = linux_api().getrandom(out.data() + done, out.size() - done, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw CryptoError("getrandom");
        }
        done += static_cast<std::size_t>(n);
    }
}

} // namespace wolng
