// SPDX-License-Identifier: AGPL-3.0-or-later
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
