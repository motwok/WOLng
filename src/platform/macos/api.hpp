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

#pragma once

#include <CommonCrypto/CommonHMAC.h>
#include <Security/SecRandom.h>
#include <libproc.h>
#include <sys/event.h>
#include <sys/types.h>

#include "platform/api_pointer.hpp"

namespace wolng {

// macOS functions used by the platform layer; tests replace entries to reach error paths.
struct MacApi {
    WOLNG_API_FN(kqueue);
    WOLNG_API_FN(kevent);
    WOLNG_API_FN(SecRandomCopyBytes);
    WOLNG_API_FN(proc_listallpids);
    WOLNG_API_FN(proc_pidpath);
};

MacApi& mac_api();

} // namespace wolng
