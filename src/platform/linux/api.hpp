// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <openssl/evp.h>
#include <sys/random.h>

namespace wolng {

// Linux functions used by the platform layer; tests replace entries to reach error paths.
struct LinuxApi {
    decltype(&::EVP_MAC_fetch) EVP_MAC_fetch = &::EVP_MAC_fetch;
    decltype(&::EVP_MAC_free) EVP_MAC_free = &::EVP_MAC_free;
    decltype(&::EVP_MAC_CTX_new) EVP_MAC_CTX_new = &::EVP_MAC_CTX_new;
    decltype(&::EVP_MAC_CTX_free) EVP_MAC_CTX_free = &::EVP_MAC_CTX_free;
    decltype(&::EVP_MAC_init) EVP_MAC_init = &::EVP_MAC_init;
    decltype(&::EVP_MAC_update) EVP_MAC_update = &::EVP_MAC_update;
    decltype(&::EVP_MAC_final) EVP_MAC_final = &::EVP_MAC_final;
    decltype(&::getrandom) getrandom = &::getrandom;
};

LinuxApi& linux_api();

} // namespace wolng
