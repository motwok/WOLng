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
