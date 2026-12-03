// SPDX-License-Identifier: AGPL-3.0-or-later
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
