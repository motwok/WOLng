// SPDX-License-Identifier: AGPL-3.0-or-later
#if defined(__APPLE__)
// memset_s; must come before the first system header.
#define __STDC_WANT_LIB_EXT1__ 1
#endif
#include "core/secret.hpp"

#if defined(_WIN32)
#include <windows.h>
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
