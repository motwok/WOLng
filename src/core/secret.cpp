// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/secret.hpp"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#define __STDC_WANT_LIB_EXT1__ 1
#include <string.h>
#else
#include <string.h>
#endif

namespace wolng {

void secure_zero(void* data, std::size_t size)
{
    if (size == 0) {
        return;
    }
#if defined(_WIN32)
    SecureZeroMemory(data, size);
#elif defined(__APPLE__)
    memset_s(data, size, 0, size);
#else
    explicit_bzero(data, size);
#endif
}

} // namespace wolng
